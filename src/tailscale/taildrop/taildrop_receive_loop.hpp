#ifndef KTAILCTL_TAILSCALE_TAILDROP_TAILDROP_RECEIVE_LOOP_HPP
#define KTAILCTL_TAILSCALE_TAILDROP_TAILDROP_RECEIVE_LOOP_HPP

#include "taildrop_receive_files.hpp"
#include "taildrop_receiver.hpp"
#include <condition_variable>
#include <mutex>

namespace Taildrop
{

struct ReceiveState {
    const quint64 id = nextTaildropJobId();
    std::atomic<qint64> bytes{0}; // of the file being fetched, updated from a Go thread
};

/// The loop of one run of the receiver. Lives on the thread of the run and only talks to the receiver with queued calls.
class TaildropReceiveLoop
{
public:
    TaildropReceiveLoop(TaildropReceiver *receiver,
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
        QString error; // empty on success
        QString kind;
    };

    struct RememberedFile {
        bool saved = false; // only the delete is left to do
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

    void setState(TaildropReceiver::State state, const QString &error = {});

    void end(const QString &error, bool accessDenied);

    [[nodiscard]] auto checkDirectory() const -> QString;

    void forgetGone(const QList<InboxFile> &files);

    void receive(const InboxFile &file);

    // Removes a saved file from the inbox. Also done when stopping, or it would be received again.
    void remove(const InboxFile &file);

    void failed(const InboxFile &file, const QString &error, bool announce, bool backoff);

    // Returns early if the run is stopped.
    void pause();

    // Takes ownership of the string returned by the wrapper.
    static auto parseResult(char *json) -> TaildropReceiveLoop::InboxResult;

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
}

#endif
