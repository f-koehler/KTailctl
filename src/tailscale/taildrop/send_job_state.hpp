#ifndef KTAILCTL_TAILDROP_SEND_JOB_STATE_HPP
#define KTAILCTL_TAILDROP_SEND_JOB_STATE_HPP

#include <atomic>
#include <libktailctl_wrapper.h>
#include <mutex>
#include <qtypes.h>

namespace Taildrop
{
/**
 * State shared between a SendJob (main thread) and its worker (ThreadWeaver thread) and, through the progress callback, the Go wrapper.
 *
 * It is reference counted so that it outlives the KJob if the job is killed and deleted while a transfer is still winding down.
 */
// NOLINTBEGIN(cppcoreguidelines-non-private-member-variables-in-classes,misc-non-private-member-variables-in-classes)
struct SendJobState {
    explicit SendJobState(quint64 jobId)
        : id(jobId)
    {
    }

    /// Job ID used to address this transfer in the Go wrapper.
    const quint64 id;
    /// Index of the file currently being transferred (== number of files completed).
    std::atomic<qsizetype> currentFileIndex{0};
    /// Bytes of the current file sent so far, updated from a Go thread.
    std::atomic<qint64> currentFileBytes{0};

    /// Cancel the running and all following transfers.
    void cancel()
    {
        const std::scoped_lock lock(mutex);
        if (!released) {
            tailscaleTaildropCancel(id);
        }
    }

    /// Release the job in the Go wrapper. After this, cancel() is a no-op.
    void release()
    {
        const std::scoped_lock lock(mutex);
        if (!released) {
            released = true;
            tailscaleTaildropRelease(id);
        }
    }

private:
    std::mutex mutex;
    bool released = false;
};
// NOLINTEND(cppcoreguidelines-non-private-member-variables-in-classes,misc-non-private-member-variables-in-classes)
}

#endif
