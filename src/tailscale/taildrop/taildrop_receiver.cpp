#include "taildrop_receiver.hpp"
#include "ktailctl_config.h"
#include "logging_taildrop.hpp"
#include "taildrop_receive_loop.hpp"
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

namespace
{
constexpr int ProgressIntervalMs = 250;
constexpr int RestartDelayMs = 500;
constexpr int NotificationDelayMs = 1000;
} // namespace

TaildropReceiver::TaildropReceiver(QObject *parent, std::chrono::milliseconds retryPause)
    : QObject(parent)
    , mRetryPause(retryPause)
    , mJobModel(new TaildropReceiveJobModel(this))
    , mProgressTimer(new QTimer(this))
    , mRestartTimer(new QTimer(this))
    , mNotifyTimer(new QTimer(this))
{
    mProgressTimer->setInterval(ProgressIntervalMs);
    connect(mProgressTimer, &QTimer::timeout, this, &TaildropReceiver::pollProgress);

    mRestartTimer->setInterval(RestartDelayMs);
    mRestartTimer->setSingleShot(true);
    connect(mRestartTimer, &QTimer::timeout, this, [this] {
        stop();
        start();
    });

    mNotifyTimer->setInterval(NotificationDelayMs);
    mNotifyTimer->setSingleShot(true);
    connect(mNotifyTimer, &QTimer::timeout, this, &TaildropReceiver::sendNotifications);

    connect(Config::self(), &Config::taildropReceiveDirectoryChanged, this, &TaildropReceiver::scheduleRestart);
    connect(Config::self(), &Config::taildropReceiveConflictStrategyChanged, this, &TaildropReceiver::scheduleRestart);
}

TaildropReceiver::~TaildropReceiver()
{
    halt();
}

void TaildropReceiver::start()
{
    if (running()) {
        return;
    }
    mDenied = false;
    mRun = std::make_shared<Taildrop::ReceiveState>();
    setState(State::Starting);
    mProgressTimer->start();

    mThread = std::jthread([this,
                            directory = Config::taildropReceiveDirectory().toLocalFile(),
                            strategy = Config::taildropReceiveConflictStrategy(),
                            pause = mRetryPause,
                            run = mRun](std::stop_token stop) {
        Taildrop::TaildropReceiveLoop(this, directory, strategy, pause, run, std::move(stop)).run();
    });
}

void TaildropReceiver::stop()
{
    mRestartTimer->stop();
    mDenied = false;
    halt();
    setState(State::Stopped);
}

void TaildropReceiver::scheduleRestart()
{
    if (mState != State::Stopped) {
        mRestartTimer->start();
    }
}

void TaildropReceiver::retryIfDenied()
{
    if (mDenied) {
        start();
    }
}

void TaildropReceiver::halt()
{
    if (!mRun) {
        return;
    }
    mThread.request_stop();
    tailscaleTaildropCancel(mRun->id); // interrupts the call in flight
    mThread.join();
    tailscaleTaildropRelease(mRun->id);
    mRun.reset();
    mProgressTimer->stop();
    if (mCurrentJob) {
        mCurrentJob->abort();
        mCurrentJob.clear();
    }
}

void TaildropReceiver::setState(State state, const QString &error)
{
    if (state == mState && error == mLastError) {
        return;
    }
    mState = state;
    mLastError = error;
    Q_EMIT stateChanged();
}

void TaildropReceiver::onLoopEnded(const QString &error, bool accessDenied)
{
    qCWarning(Logging::Taildrop) << "Stopped receiving:" << error;
    halt();
    mDenied = accessDenied;
    setState(State::Error, error);
}

auto TaildropReceiver::createJob(const QString &name, qint64 size) -> TaildropReceiveJob *
{
    auto *job = new TaildropReceiveJob(name, size, this);
    const auto notifyChanged = [this, job] {
        mJobModel->notifyItemChanged(job);
    };
    connect(job, &TaildropJob::progressChanged, this, notifyChanged);
    connect(job, &TaildropJob::failedChanged, this, notifyChanged);
    connect(job, &TaildropJob::dismissed, this, [this, job] {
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

void TaildropReceiver::removeJob(TaildropReceiveJob *job)
{
    mJobModel->removeItem(mJobModel->indexOf(job));
    job->deleteLater();
}

void TaildropReceiver::removeFailedJobsForFile(const QString &name, qint64 size)
{
    for (int row = mJobModel->rowCount({}) - 1; row >= 0; --row) {
        TaildropReceiveJob *job = mJobModel->at(row);
        if (job->failed() && job->currentFileName() == name && job->fileSize() == size) {
            removeJob(job);
        }
    }
}

void TaildropReceiver::onFileStarted(const QString &name, qint64 size)
{
    removeFailedJobsForFile(name, size);
    mCurrentJob = createJob(name, size);
    setState(State::Receiving);
}

void TaildropReceiver::onFileSaved(const QString &name, qint64 size)
{
    removeFailedJobsForFile(name, size);

    TaildropReceiveJob *job = mCurrentJob ? mCurrentJob.data() : createJob(name, size);
    mCurrentJob.clear();
    job->succeed();
    mSavedNotPosted.append(name);
    mNotifyTimer->start();
}

void TaildropReceiver::onFileFailed(const QString &name, qint64 size, const QString &error, bool notify)
{
    removeFailedJobsForFile(name, size);
    TaildropReceiveJob *job = mCurrentJob ? mCurrentJob.data() : createJob(name, size);
    mCurrentJob.clear();
    job->failReceive(error);

    if (notify) {
        mFailedNotPosted.append(job->errorText());
        mNotifyTimer->start();
    }
}

void TaildropReceiver::pollProgress()
{
    if (mCurrentJob && mRun) {
        mCurrentJob->setBytesReceived(mRun->bytes.load());
    }
}

void TaildropReceiver::sendNotifications()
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
