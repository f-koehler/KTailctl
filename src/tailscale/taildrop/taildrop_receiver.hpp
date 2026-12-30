#ifndef KTAILCTL_TAILSCALE_TAILDROP_TAILDROP_RECEIVER_HPP
#define KTAILCTL_TAILSCALE_TAILDROP_TAILDROP_RECEIVER_HPP

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QtQmlIntegration/qqmlintegration.h>
#include <chrono>
#include <memory>
#include <qdatetime.h>
#include <qtmetamacros.h>
#include <thread>

#include "property_list_model.hpp"
#include "taildrop_receive_job.hpp"

namespace Taildrop
{
class ReceiveLoop;
struct ReceiveState;
} // namespace Taildrop

using TaildropReceiveJobModelBase = PropertyListModel<TaildropReceiveJob, PropertyListModelOwnership::External>;

class TaildropReceiveJobModel : public TaildropReceiveJobModelBase
{
    Q_OBJECT
    QML_ANONYMOUS

public:
    using TaildropReceiveJobModelBase::TaildropReceiveJobModelBase;
};

/**
 * Moves the files that arrive via Taildrop from the inbox of tailscaled into the configured directory, like "tailscale file get --loop".
 *
 * A Taildrop::ReceiveLoop does the work on its own thread and reports back with queued calls. Everything here runs on the main thread. See
 * docs/taildrop-receiver.md.
 */
class TaildropReceiver : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Access the TaildropReceiver via Tailscale.taildropReceiver")

    Q_PROPERTY(State state READ state NOTIFY stateChanged FINAL)
    /// Whether the loop is running. It may be running in the Error state, while it retries.
    Q_PROPERTY(bool running READ running NOTIFY stateChanged FINAL)
    Q_PROPERTY(QString lastError READ lastError NOTIFY stateChanged FINAL)
    Q_PROPERTY(TaildropReceiveJobModel *jobModel READ jobModel CONSTANT FINAL)

public:
    enum class State {
        Stopped,
        Starting,
        Waiting,
        Receiving,
        Error
    };
    Q_ENUM(State)

    /// retryPause is how long to wait after a failure, shorter in tests.
    explicit TaildropReceiver(QObject *parent = nullptr, std::chrono::milliseconds retryPause = std::chrono::seconds(5));
    ~TaildropReceiver() override;
    TaildropReceiver(const TaildropReceiver &) = delete;
    TaildropReceiver(TaildropReceiver &&) = delete;
    auto operator=(const TaildropReceiver &) -> TaildropReceiver & = delete;
    auto operator=(TaildropReceiver &&) -> TaildropReceiver & = delete;

    /// Reads the config and starts the loop, does nothing if it is running.
    Q_INVOKABLE void start();
    Q_INVOKABLE void stop();

    /// Restarts soon, unless stopped. For changes of the config or the login profile.
    void scheduleRestart();
    /// Starts again if the loop ended because access was denied, for when that may have changed.
    void retryIfDenied();

    [[nodiscard]] auto state() const noexcept -> State
    {
        return mState;
    }
    [[nodiscard]] auto running() const noexcept -> bool
    {
        return mRun != nullptr;
    }
    [[nodiscard]] auto lastError() const noexcept -> const QString &
    {
        return mLastError;
    }
    [[nodiscard]] auto jobModel() const noexcept -> TaildropReceiveJobModel *
    {
        return mJobModel;
    }

Q_SIGNALS:
    void stateChanged();

private:
    friend class Taildrop::ReceiveLoop;

    // Queued from the loop, and dropped if its run is over, see Taildrop::ReceiveLoop::post().
    void onFileStarted(const QString &name, qint64 size);
    void onFileSaved(const QString &name, qint64 size, const QString &path);
    void onFileFailed(const QString &name, qint64 size, const QString &error, bool notify);
    void onLoopEnded(const QString &error, bool accessDenied);

    void setState(State state, const QString &error = {});
    void halt();
    auto createJob(const QString &name, qint64 size) -> TaildropReceiveJob *;
    void removeJob(TaildropReceiveJob *job);
    void removeFailedJobsForFile(const QString &name, qint64 size);
    void pollProgress();
    void sendNotifications();

    State mState = State::Stopped;
    QString mLastError;
    bool mDenied = false;
    std::chrono::milliseconds mRetryPause;
    TaildropReceiveJobModel *mJobModel;
    QPointer<TaildropReceiveJob> mCurrentJob;
    QTimer *mProgressTimer;
    QTimer *mRestartTimer;
    QTimer *mNotifyTimer;
    QStringList mSavedNotPosted;
    QStringList mFailedNotPosted;
    std::shared_ptr<Taildrop::ReceiveState> mRun; // of the current run
    std::jthread mThread;
};

#endif
