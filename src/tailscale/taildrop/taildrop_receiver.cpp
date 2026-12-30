#include "taildrop_receiver.hpp"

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
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <libktailctl_wrapper.h>
#include <mutex>
#include <qcontainerfwd.h>
#include <qdatetime.h>
#include <qdir.h>
#include <qfileinfo.h>
#include <qhashfunctions.h>
#include <utility>

#include "ktailctl_config.h"
#include "logging_taildrop.hpp"
#include "taildrop_receive_files.hpp"
#include "tailscale/go_string.hpp"

namespace
{
constexpr int ProgressIntervalMs = 250;
constexpr int RestartDelayMs = 500;
constexpr int NotificationDelayMs = 1000;
constexpr std::chrono::seconds ListWait{3600};
constexpr int MaxBackoffFactor = 60; // 5 minutes
} // namespace

namespace Taildrop
{
/// Shared between the receiver, the loop of one run and, through the progress callback, the Go wrapper.
struct ReceiveState {
    const quint64 id = nextTaildropJobId();
    std::atomic<qint64> bytes{0}; // of the file being fetched, updated from a Go thread
};
} // namespace Taildrop

extern "C" void taildropReceiveProgressCallback(void *userdata, int64_t bytes)
{
    static_cast<Taildrop::ReceiveState *>(userdata)->bytes.store(bytes);
}

namespace Taildrop
{
namespace
{
struct InboxFile {
    QString name;
    qint64 size = 0;
};

struct InboxResult {
    QList<InboxFile> files;
    QString error; // empty on success
    QString kind;
};

// Takes ownership of the string returned by the wrapper.
auto parseResult(char *json) -> InboxResult
{
    const std::unique_ptr<char, decltype(&free)> owner(json, &free);
    const QJsonObject object = QJsonDocument::fromJson(QByteArray(json)).object();
    if (object.isEmpty()) {
        return {.files = {}, .error = QStringLiteral("invalid reply"), .kind = QStringLiteral("other")};
    }
    InboxResult result{.files = {}, .error = object.value(u"error").toString(), .kind = object.value(u"kind").toString()};
    const QJsonArray files = object.value(u"files").toArray();
    for (const auto &value : files) {
        const QJsonObject file = value.toObject();
        result.files.append({.name = file.value(u"name").toString(), .size = file.value(u"size").toInteger()});
    }
    return result;
}

struct RememberedFile {
    bool saved = false; // only the delete is left to do
    std::chrono::milliseconds delay{0}; // backoff
    std::chrono::steady_clock::time_point retryAt{};
};
} // namespace

/// The loop of one run of the receiver. Lives on the thread of the run and only talks to the receiver with queued calls.
class ReceiveLoop
{
public:
    ReceiveLoop(TaildropReceiver *receiver,
                QString directory,
                ConflictStrategy strategy,
                std::chrono::milliseconds retryPause,
                std::shared_ptr<ReceiveState> run,
                std::stop_token stop)
        : mReceiver(receiver)
        , mDirectory(std::move(directory))
        , mStrategy(strategy)
        , mRetryPause(retryPause)
        , mRun(std::move(run))
        , mStop(std::move(stop))
        , mStartTime(QDateTime::currentDateTime())
    {
    }

    void run()
    {
        mStartTime = QDateTime::currentDateTime();
        if (const QString error = checkDirectory(); !error.isEmpty()) {
            end(error, false);
            return;
        }

        std::chrono::seconds wait{0}; // to learn quickly whether the inbox is usable
        while (!mEnded && !mStop.stop_requested()) {
            const InboxResult listing = parseResult(tailscaleTaildropWaitingFiles(mRun->id, wait.count()));
            if (mStop.stop_requested() || listing.kind == u"cancelled") {
                return;
            }
            if (listing.kind == u"accessDenied") {
                end(listing.error, true);
                return;
            }
            if (!listing.error.isEmpty()) {
                setState(TaildropReceiver::State::Error, listing.error);
                pause();
                wait = std::chrono::seconds{0};
                continue;
            }

            forgetGone(listing.files);
            setState(TaildropReceiver::State::Waiting);
            for (const InboxFile &file : listing.files) {
                if (mEnded || mStop.stop_requested()) {
                    return;
                }
                receive(file);
                setState(TaildropReceiver::State::Waiting);
            }

            // Files that are left over keep a blocking wait from blocking.
            if (mRemembered.isEmpty()) {
                wait = ListWait;
            } else {
                pause();
                wait = std::chrono::seconds{0};
            }
        }
    }

private:
    using Key = std::pair<QString, qint64>; // name and size

    // Calls the receiver on its thread, unless it has moved on to another run by then.
    template<typename F>
    void post(F call)
    {
        QMetaObject::invokeMethod(
            mReceiver,
            [receiver = mReceiver, id = mRun->id, call = std::move(call)]() {
                if (receiver->mRun && receiver->mRun->id == id) {
                    call(*receiver);
                }
            },
            Qt::QueuedConnection);
    }

    void setState(TaildropReceiver::State state, const QString &error = {})
    {
        post([state, error](TaildropReceiver &receiver) {
            receiver.setState(state, error);
        });
    }

    void end(const QString &error, bool accessDenied)
    {
        mEnded = true;
        post([error, accessDenied](TaildropReceiver &receiver) {
            receiver.onLoopEnded(error, accessDenied);
        });
    }

    [[nodiscard]] auto checkDirectory() const -> QString
    {
        // Only the default is created: a directory the user chose may be on a disk that is not mounted.
        if (mDirectory == Config::self()->defaultTaildropReceiveDirectoryValue().toLocalFile()) {
            QDir().mkpath(mDirectory);
        }
        if (!QDir::isAbsolutePath(mDirectory) || !QDir(mDirectory).exists()) {
            return QCoreApplication::translate("Taildrop", "The download directory %1 does not exist").arg(mDirectory);
        }
        if (QFileInfo::exists(QStringLiteral("/.flatpak-info")) && QStorageInfo(mDirectory).fileSystemType() == "tmpfs") {
            return QCoreApplication::translate("Taildrop", "Choose a download directory, files in %1 would be lost").arg(mDirectory);
        }
        const auto probe = createPartFile(mDirectory);
        if (!probe) {
            return probe.error();
        }
        QFile::remove(*probe);

        // remove old partial downloads
        std::ranges::for_each(QDir(mDirectory).entryInfoList({QStringLiteral(".ktailctl-receive-*.part")}, QDir::Files | QDir::Hidden),
                              [this](const QFileInfo &info) {
                                  if (info.lastModified() < mStartTime) {
                                      QFile::remove(info.filePath());
                                  }
                              });

        return {};
    }

    void forgetGone(const QList<InboxFile> &files)
    {
        mRemembered.removeIf([&files](const auto &entry) {
            return std::ranges::none_of(files, [&entry](const InboxFile &file) {
                return Key{file.name, file.size} == entry.key();
            });
        });
    }

    void receive(const InboxFile &file)
    {
        const Key key{file.name, file.size};
        const auto known = mRemembered.constFind(key);
        if (known != mRemembered.cend()) {
            if (known->saved) {
                remove(file);
                return;
            }
            if (std::chrono::steady_clock::now() < known->retryAt) {
                return;
            }
        }
        const bool announce = known == mRemembered.cend();

        if (!isSafeFileName(file.name)) {
            failed(file, QCoreApplication::translate("Taildrop", "Invalid file name"), announce, false);
            return;
        }
        if (mStrategy == ConflictStrategy::Skip && pathExists(QDir(mDirectory).filePath(file.name))) {
            failed(file, QCoreApplication::translate("Taildrop", "A file with this name exists already"), announce, false);
            return;
        }

        mRun->bytes.store(0);
        post([file](TaildropReceiver &receiver) {
            receiver.onFileStarted(file.name, file.size);
        });

        const auto part = createPartFile(mDirectory);
        if (!part) {
            failed(file, part.error(), announce, true);
            return;
        }
        const auto removePart = qScopeGuard([&part] {
            QFile::remove(*part);
        });

        GoStringHolder name(file.name);
        GoStringHolder path(*part);
        const InboxResult fetched = parseResult(tailscaleTaildropFetch(mRun->id, name.get(), path.get(), &taildropReceiveProgressCallback, mRun.get()));
        if (mStop.stop_requested() || fetched.kind == u"cancelled") {
            return;
        }
        if (fetched.kind == u"accessDenied") {
            end(fetched.error, true);
            return;
        }
        if (!fetched.error.isEmpty()) {
            failed(file, fetched.error, announce, true);
            return;
        }

        const auto saved = commitFile(*part, mDirectory, file.name, mStrategy, mStop);
        if (!saved) {
            if (!mStop.stop_requested()) {
                failed(file, saved.error(), announce, true);
            }
            return;
        }
        post([file, savedPath = *saved](TaildropReceiver &receiver) {
            receiver.onFileSaved(file.name, file.size, savedPath);
        });
        remove(file);
    }

    // Removes a saved file from the inbox. Also done when stopping, or it would be received again.
    void remove(const InboxFile &file)
    {
        GoStringHolder name(file.name);
        const InboxResult result = parseResult(tailscaleTaildropDeleteFile(name.get()));
        if (result.error.isEmpty()) {
            mRemembered.remove({file.name, file.size});
            return;
        }
        qCWarning(Logging::Taildrop) << "Cannot remove" << file.name << "from the inbox:" << result.error;
        mRemembered[{file.name, file.size}].saved = true;
        if (result.kind == u"accessDenied") {
            end(result.error, true);
        }
    }

    void failed(const InboxFile &file, const QString &error, bool announce, bool backoff)
    {
        RememberedFile &entry = mRemembered[{file.name, file.size}];
        if (backoff) {
            entry.delay = entry.delay.count() == 0 ? mRetryPause : std::min(entry.delay * 2, mRetryPause * MaxBackoffFactor);
            entry.retryAt = std::chrono::steady_clock::now() + entry.delay;
        }
        qCWarning(Logging::Taildrop) << "Failed to receive" << file.name << ":" << error;
        if (announce || backoff) {
            post([file, error, announce](TaildropReceiver &receiver) {
                receiver.onFileFailed(file.name, file.size, error, announce);
            });
        }
    }

    // Returns early if the run is stopped.
    void pause()
    {
        std::unique_lock lock(mMutex);
        mWakeUp.wait_for(lock, mStop, mRetryPause, [] {
            return false;
        });
    }

    TaildropReceiver *mReceiver;
    const QString mDirectory;
    const ConflictStrategy mStrategy;
    const std::chrono::milliseconds mRetryPause;
    std::shared_ptr<ReceiveState> mRun;
    std::stop_token mStop;
    bool mEnded = false;
    QHash<Key, RememberedFile> mRemembered;
    std::mutex mMutex;
    std::condition_variable_any mWakeUp; // NOSONAR: std::condition_variable cannot wait on a std::stop_token
    QDateTime mStartTime; // to prune old partial files
};
} // namespace Taildrop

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
        Taildrop::ReceiveLoop(this, directory, strategy, pause, run, std::move(stop)).run();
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
    connect(job, &TaildropReceiveJob::phaseChanged, this, notifyChanged);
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

void TaildropReceiver::onFileSaved(const QString &name, qint64 size, const QString &path)
{
    removeFailedJobsForFile(name, size);

    TaildropReceiveJob *job = mCurrentJob ? mCurrentJob.data() : createJob(name, size);
    mCurrentJob.clear();
    job->succeed(path);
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
