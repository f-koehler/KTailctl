#include "taildrop_receive_job.hpp"

#include <KJob>
#include <QString>
#include <algorithm>

TaildropReceiveJob::TaildropReceiveJob(const QString &fileName, qint64 fileSize, QObject *parent)
    : TaildropJob(parent)
    , mFileSize(fileSize)
{
    setCurrentFileName(fileName);
}

void TaildropReceiveJob::start()
{
    // The receiver thread does the copying, there is nothing to launch here.
    setTotalAmount(KJob::Bytes, static_cast<qulonglong>(mFileSize));
}

void TaildropReceiveJob::setBytesReceived(qint64 num_bytes)
{
    const auto bytes = static_cast<qulonglong>(std::clamp<qint64>(num_bytes, 0, mFileSize));
    if (isFinished() || bytes == processedAmount(KJob::Bytes)) {
        return;
    }
    setProcessedAmount(KJob::Bytes, bytes);
    Q_EMIT progressChanged();
}

void TaildropReceiveJob::succeed(const QString &filePath)
{
    if (isFinished()) {
        return;
    }
    setBytesReceived(mFileSize);
    mFilePath = filePath;
    mPhase = Phase::Done;
    Q_EMIT phaseChanged();
    emitResult();
}

void TaildropReceiveJob::failReceive(const QString &errorMessage)
{
    if (isFinished()) {
        return;
    }
    fail(tr("Failed to receive %1: %2").arg(currentFileName(), errorMessage), errorMessage);
}

void TaildropReceiveJob::abort()
{
    if (isFinished()) {
        return;
    }
    // Not kill(): without doKill() it does nothing.
    setError(KJob::KilledJobError);
    emitResult();
}

auto TaildropReceiveJob::fileSize() const noexcept -> qint64
{
    return mFileSize;
}

auto TaildropReceiveJob::filePath() const noexcept -> const QString &
{
    return mFilePath;
}

auto TaildropReceiveJob::phase() const noexcept -> Phase
{
    return mPhase;
}
