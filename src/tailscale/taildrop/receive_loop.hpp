#ifndef KTAILCTL_TAILSCALE_TAILDROP_RECEIVE_LOOP_HPP
#define KTAILCTL_TAILSCALE_TAILDROP_RECEIVE_LOOP_HPP

#include "job.hpp"
#include "receive_files.hpp"
#include "receiver.hpp"
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QMetaObject>
#include <QString>
#include <Qt>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <qtypes.h>
#include <stop_token>
#include <utility>

namespace Taildrop
{
// Shared by the receiver and the thread of the run, so that the job is released when both are done with it.
struct ReceiveState {
    ReceiveState() = default;
    ~ReceiveState();
    ReceiveState(const ReceiveState &) = delete;
    ReceiveState(ReceiveState &&) = delete;
    auto operator=(const ReceiveState &) -> ReceiveState & = delete;
    auto operator=(ReceiveState &&) -> ReceiveState & = delete;

    const quint64 id = nextJobId();
    std::atomic<qint64> bytes{0}; // of the file being fetched, updated from a Go thread
};

/// The loop of one run of the receiver. Lives on the thread of the run and only talks to the receiver with queued calls.
class ReceiveLoop
{
public:
    ReceiveLoop(Receiver *receiver,
                QString directory,
                ConflictStrategy strategy,
                std::chrono::milliseconds retryPause,
                std::shared_ptr<ReceiveState> run,
                std::stop_token stop);

    void run();

private:
    struct InboxFile {
        QString name;
        qint64 size = 0;
    };

    struct InboxResult {
        QList<InboxFile> files;
        QString profile; // whose inbox the files are in
        QString error; // empty on success
        QString kind;
    };

    struct RememberedFile {
        QString savedAs; // set if saved but maybe still in the inbox
        std::chrono::milliseconds delay{0}; // backoff
        std::chrono::steady_clock::time_point retryAt{};
    };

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

    void setState(Receiver::State state, const QString &error = {});

    void end(const QString &error, bool accessDenied);

    [[nodiscard]] auto checkDirectory() const -> QString;

    void forgetGone(const QList<InboxFile> &files);

    void receive(const InboxFile &file);

    // Removes a file that was saved as savedAs from the inbox. Also done when stopping, or it would be received again.
    void remove(const InboxFile &file, const QString &savedAs);

    void failed(const InboxFile &file, const QString &error, bool announce, bool backoff);

    void backOff(RememberedFile &entry) const;

    // Returns early if the run is stopped.
    void pause();

    // Takes ownership of the string returned by the wrapper.
    static auto parseResult(char *json) -> ReceiveLoop::InboxResult;

    Receiver *mReceiver;
    const QString mDirectory;
    const ConflictStrategy mStrategy;
    const std::chrono::milliseconds mRetryPause;
    std::shared_ptr<ReceiveState> mRun;
    std::stop_token mStop;
    bool mEnded = false;
    QHash<Key, RememberedFile> mRemembered;
    QString mProfile; // of the last listing
    std::mutex mMutex;
    std::condition_variable_any mWakeUp; // NOSONAR: std::condition_variable cannot wait on a std::stop_token
    QDateTime mStartTime; // to prune old partial files
};

} // namespace Taildrop

#endif
