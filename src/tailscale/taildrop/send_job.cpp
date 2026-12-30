#include "send_job.hpp"
#include "job.hpp"
#include "logging_taildrop.hpp"
#include "send_job_state.hpp"
#include "tailscale/go_string.hpp"
#include "tailscale/run_in_background.hpp"
#include <KJob>
#include <QDebug>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <libktailctl_wrapper.h>
#include <memory>
#include <numeric>
#include <qtmetamacros.h>
#include <qtypes.h>
#include <ranges>
#include <utility>

// Invoked by the Go wrapper on one of its threads whenever more of the current file has been sent.
extern "C" void taildropProgressCallback(void *userdata, int64_t bytesSent)
{
    static_cast<Taildrop::SendJobState *>(userdata)->currentFileBytes.store(bytesSent);
}

namespace Taildrop
{

namespace
{
struct WorkerResult {
    qsizetype filesSent = 0;
    QString errorMessage;
};

// Runs on a ThreadWeaver worker thread: sends all files one after another, stopping at the first failure.
auto sendFiles(SendJobState &state, const QString &peerId, const QStringList &files) -> WorkerResult
{
    WorkerResult result;
    GoStringHolder goPeerId(peerId);
    for (const QString &file : files) {
        state.currentFileBytes.store(0);
        GoStringHolder goPath(file);
        const std::unique_ptr<char, decltype(&free)> error(tailscaleTaildropSendFile(state.id, goPeerId.get(), goPath.get(), &taildropProgressCallback, &state),
                                                           &free);
        if (error) {
            result.errorMessage = QString::fromUtf8(error.get());
            return result;
        }
        ++result.filesSent;
        state.currentFileIndex.store(result.filesSent);
    }
    return result;
}
} // namespace

SendJob::SendJob(QString peerId, QString peerName, QStringList files, QObject *parent)
    : Job(parent)
    , mPeerId(std::move(peerId))
    , mPeerName(std::move(peerName))
    , mFiles(std::move(files))
    , mProgressTimer(new QTimer(this))
    , mState(std::make_shared<SendJobState>(nextJobId()))
{
    setCapabilities(KJob::Killable);
    if (!mFiles.isEmpty()) {
        setCurrentFileName(QFileInfo(mFiles.constFirst()).fileName());
    }
    mProgressTimer->setInterval(ProgressIntervalMs);
    connect(mProgressTimer, &QTimer::timeout, this, &SendJob::updateProgress);
}

SendJob::~SendJob()
{
    if (!mWorkerStarted) {
        // The worker was never started, so nobody else will release the job in the Go wrapper.
        mState->release();
    }
}

void SendJob::start()
{
    if (mFiles.isEmpty()) {
        emitResult();
        return;
    }

    mFileSizes = std::ranges::to<QList<qint64>>(mFiles | std::views::transform([](const QString &file) {
                                                    return QFileInfo(file).size();
                                                }));
    setTotalAmount(KJob::Files, static_cast<qulonglong>(mFiles.size()));
    setTotalAmount(KJob::Bytes, static_cast<qulonglong>(std::accumulate(mFileSizes.cbegin(), mFileSizes.cend(), qint64{0})));
    Q_EMIT description(this, tr("Sending files via Taildrop"), qMakePair(tr("To"), mPeerName));
    updateProgress();
    mProgressTimer->start();

    qCInfo(Logging::Taildrop) << "Sending" << mFiles.size() << "file(s) to" << mPeerName << mPeerId;

    mWorkerStarted = true;
    // The job may have been killed and deleted by the time the worker finishes, in which case the result is dropped.
    runInBackground(
        this,
        [state = mState, peerId = mPeerId, files = mFiles]() {
            const WorkerResult result = sendFiles(*state, peerId, files);
            state->release();
            return result;
        },
        [](SendJob &job, const WorkerResult &result) {
            job.onWorkerFinished(result.filesSent, result.errorMessage);
        });
}

void SendJob::cancel()
{
    if (!isFinished()) {
        kill(KJob::EmitResult);
    }
}

auto SendJob::doKill() -> bool
{
    qCInfo(Logging::Taildrop) << "Cancelling transfer to" << mPeerName;
    mProgressTimer->stop();
    mState->cancel();
    return true;
}

void SendJob::updateProgress()
{
    const qsizetype currentFileIndex = mState->currentFileIndex.load();
    const qint64 currentFileBytes = mState->currentFileBytes.load();

    bool changed = false;
    qint64 bytes = std::accumulate(mFileSizes.cbegin(), mFileSizes.cbegin() + std::min(currentFileIndex, mFileSizes.size()), qint64{0});
    if (currentFileIndex < mFileSizes.size()) {
        bytes += std::min(currentFileBytes, mFileSizes.at(currentFileIndex));
        if (currentFileIndex != mLastReportedFile) {
            mLastReportedFile = currentFileIndex;
            setCurrentFileName(QFileInfo(mFiles.at(currentFileIndex)).fileName());
            changed = true;
            Q_EMIT infoMessage(this, tr("Sending %1").arg(currentFileName()));
        }
    }

    changed = changed || (currentFileIndex != mFilesSent) || (static_cast<qulonglong>(bytes) != processedAmount(KJob::Bytes));
    mFilesSent = currentFileIndex;
    setProcessedAmount(KJob::Files, static_cast<qulonglong>(currentFileIndex));
    setProcessedAmount(KJob::Bytes, static_cast<qulonglong>(bytes));
    if (changed) {
        Q_EMIT progressChanged();
    }
}

void SendJob::onWorkerFinished(qsizetype numFilesSent, const QString &errorMsg)
{
    // A cancelled job is already finished and its outcome reported, the worker only winds down afterwards. That must not turn into a failure on top.
    if (isFinished()) {
        return;
    }
    mProgressTimer->stop();
    updateProgress();

    const QString file = numFilesSent < mFiles.size() ? QFileInfo(mFiles.at(numFilesSent)).fileName() : QString();
    if (errorMsg.isEmpty()) {
        qCInfo(Logging::Taildrop) << "Sent" << numFilesSent << "file(s) to" << mPeerName;
        emitResult();
        return;
    }
    qCWarning(Logging::Taildrop) << "Failed to send" << file << "to" << mPeerName << ":" << errorMsg;
    fail(tr("Failed to send %1 to %2: %3").arg(file, mPeerName, errorMsg), errorMsg);
}
} // namespace Taildrop
