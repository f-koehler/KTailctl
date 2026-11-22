#ifndef KTAILCTL_RUN_IN_BACKGROUND_HPP
#define KTAILCTL_RUN_IN_BACKGROUND_HPP

#include <QCoreApplication>
#include <QMetaObject>
#include <QPointer>
#include <threadweaver/lambda.h>
#include <threadweaver/queue.h>
#include <threadweaver/queueing.h>
#include <utility>

// Runs a blocking function (typically a call into the Go wrapper) on a ThreadWeaver worker thread and delivers its result back on the main thread.
//
//     runInBackground(
//         this,
//         [target = mAddress]() { return performPing(target); },
//         [](Pinger &pinger, const PingSample &sample) { pinger.onSampleReady(sample); });
//
// `work` is called without arguments on the worker thread and returns the result. `done` is then called on the main thread as done(*receiver, result).
// Both are copied, so they must not capture anything that is not safe to use from another thread (capture by value, never `this`).
//
// The receiver may be destroyed while the work is still running (e.g. a cancelled job that deletes itself). It is therefore only tracked through a QPointer
// and never dereferenced on the worker thread; if it is gone by the time the result arrives, `done` is skipped. The hop to the main thread goes through
// qApp rather than the receiver for the same reason: asking a possibly dangling receiver for its thread would already be a use-after-free.
template<typename Receiver, typename Work, typename Done>
void runInBackground(Receiver *receiver, Work work, Done done)
{
    const QPointer<Receiver> self(receiver);
    ThreadWeaver::Queue::instance()->enqueue(ThreadWeaver::make_job([self, work = std::move(work), done = std::move(done)]() -> void {
        auto result = work();
        QMetaObject::invokeMethod(qApp, [self, done, result = std::move(result)]() -> void {
            if (self) {
                done(*self, result);
            }
        });
    }));
}

#endif // KTAILCTL_RUN_IN_BACKGROUND_HPP
