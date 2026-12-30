#include "receiver.hpp"
#include "ktailctl_config.h"
#include "logging_taildrop.hpp"
#include "receive_loop.hpp"
#include "tailscale/go_string.hpp"
#include <KNotification>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QMetaObject>
#include <QScopeGuard>
#include <QStorageInfo>
#include <libktailctl_wrapper.h>
#include <qcontainerfwd.h>
#include <qdatetime.h>
#include <qdir.h>
#include <qfileinfo.h>
#include <qhashfunctions.h>
#include <utility>

namespace Taildrop
{
namespace
{
constexpr int ProgressIntervalMs = 250;
constexpr int RestartDelayMs = 500;
constexpr int NotificationDelayMs = 1000;
} // namespace

Receiver::Receiver(QObject *parent, std::chrono::milliseconds retryPause)
    : QObject(parent)
    , mRetryPause(retryPause)
    , mJobModel(new ReceiveJobModel(this))
    , mProgressTimer(new QTimer(this))
    , mRestartTimer(new QTimer(this))
    , mNotifyTimer(new QTimer(this))
{
    mProgressTimer->setInterval(ProgressIntervalMs);
    connect(mProgressTimer, &QTimer::timeout, this, &Receiver::pollProgress);

    mRestartTimer->setInterval(RestartDelayMs);
    mRestartTimer->setSingleShot(true);
    connect(mRestartTimer, &QTimer::timeout, this, [this] {
        stop();
        start();
    });

    mNotifyTimer->setInterval(NotificationDelayMs);
    mNotifyTimer->setSingleShot(true);
    connect(mNotifyTimer, &QTimer::timeout, this, &Receiver::sendNotifications);

    connect(Config::self(), &Config::taildropReceiveDirectoryChanged, this, &Receiver::scheduleRestart);
    connect(Config::self(), &Config::taildropReceiveConflictStrategyChanged, this, &Receiver::scheduleRestart);
}

Receiver::~Receiver()
{
    halt();
}

void Receiver::start()
{
    if (running()) {
        return;
    }
    mDenied = false;
    mRun = std::make_shared<ReceiveState>();
    setState(State::Starting);
    mProgressTimer->start();

    mThread = std::jthread([this,
                            directory = Config::taildropReceiveDirectory().toLocalFile(),
                            strategy = Config::taildropReceiveConflictStrategy(),
                            pause = mRetryPause,
                            run = mRun,
                            previous = std::move(mThread)](std::stop_token stop) mutable {
        // A stopped run may still be blocked in the filesystem. Runs must not overlap, so wait for it here rather than on the UI thread.
        if (previous.joinable()) {
            previous.join();
        }
        ReceiveLoop(this, directory, strategy, pause, run, std::move(stop)).run();
    });
}

void Receiver::stop()
{
    mRestartTimer->stop();
    mDenied = false;
    halt();
    setState(State::Stopped);
}

void Receiver::scheduleRestart()
{
    if (mState != State::Stopped) {
        mRestartTimer->start();
    }
}

void Receiver::retryIfDenied()
{
    if (mDenied) {
        start();
    }
}

void Receiver::halt()
{
    if (!mRun) {
        return;
    }
    mThread.request_stop();
    tailscaleTaildropCancel(mRun->id); // interrupts the call in flight
    mRun.reset();
    mProgressTimer->stop();
    if (mCurrentJob) {
        mCurrentJob->abort();
        mCurrentJob.clear();
    }
}

void Receiver::setState(State newState, const QString &error)
{
    if (newState == mState && error == mLastError) {
        return;
    }
    mState = newState;
    mLastError = error;
    Q_EMIT stateChanged();
}

void Receiver::onLoopEnded(const QString &error, bool accessDenied)
{
    qCWarning(Logging::Taildrop) << "Stopped receiving:" << error;
    halt();
    mDenied = accessDenied;
    setState(State::Error, error);
}

auto Receiver::createJob(const QString &name, qint64 size) -> ReceiveJob *
{
    auto *job = new ReceiveJob(name, size, this);
    const auto notifyChanged = [this, job] {
        mJobModel->notifyItemChanged(job);
    };
    connect(job, &Job::progressChanged, this, notifyChanged);
    connect(job, &Job::failedChanged, this, notifyChanged);
    connect(job, &Job::dismissed, this, [this, job] {
        removeJob(job);
    });
    // Failed jobs stay until they are dismissed.
    connect(job, &KJob::result, this, [this, job] {
        if (!job->failed()) {
            mJobModel->removeItem(mJobModel->indexOf(job));
        }
    });
    mJobModel->addItem(job);
    job->start();
    return job;
}

void Receiver::removeJob(ReceiveJob *job)
{
    mJobModel->removeItem(mJobModel->indexOf(job));
    job->deleteLater();
}

void Receiver::removeFailedJobsForFile(const QString &name, qint64 size)
{
    for (int row = mJobModel->rowCount({}) - 1; row >= 0; --row) {
        ReceiveJob *job = mJobModel->at(row);
        if (job->failed() && job->currentFileName() == name && job->fileSize() == size) {
            removeJob(job);
        }
    }
}

void Receiver::onFileStarted(const QString &name, qint64 size)
{
    removeFailedJobsForFile(name, size);
    mCurrentJob = createJob(name, size);
    setState(State::Receiving);
}

void Receiver::onFileSaved(const QString &name, qint64 size)
{
    removeFailedJobsForFile(name, size);

    ReceiveJob *job = mCurrentJob ? mCurrentJob.data() : createJob(name, size);
    mCurrentJob.clear();
    job->succeed();
    mSavedNotPosted.append(name);
    mNotifyTimer->start();
}

void Receiver::onFileFailed(const QString &name, qint64 size, const QString &error, bool notify)
{
    removeFailedJobsForFile(name, size);
    ReceiveJob *job = mCurrentJob ? mCurrentJob.data() : createJob(name, size);
    mCurrentJob.clear();
    job->failReceive(error);

    if (notify) {
        mFailedNotPosted.append(job->errorText());
        mNotifyTimer->start();
    }
}

void Receiver::pollProgress()
{
    if (mCurrentJob && mRun) {
        mCurrentJob->setBytesReceived(mRun->bytes.load());
    }
}

void Receiver::sendNotifications()
{
    // Names come from a remote peer and Plasma renders notification text as rich text.
    if (!mSavedNotPosted.isEmpty() && Config::self()->notificationTaildropReceiveCompleted()) {
        const QString text =
            mSavedNotPosted.size() == 1 ? tr("Received %1").arg(mSavedNotPosted.constFirst()) : tr("Received %1 files").arg(mSavedNotPosted.size());
        KNotification::event(QStringLiteral("taildrop-received"), tr("Taildrop"), text.toHtmlEscaped(), QStringLiteral("document-save"));
    }
    if (!mFailedNotPosted.isEmpty() && Config::self()->notificationTaildropReceiveFailed()) {
        const QString text = mFailedNotPosted.size() == 1 ? mFailedNotPosted.constFirst() : tr("Failed to receive %1 files").arg(mFailedNotPosted.size());
        KNotification::event(QStringLiteral("taildrop-receive-failed"), tr("Taildrop failed"), text.toHtmlEscaped(), QStringLiteral("document-save"));
    }
    mSavedNotPosted.clear();
    mFailedNotPosted.clear();
}
} // namespace Taildrop
