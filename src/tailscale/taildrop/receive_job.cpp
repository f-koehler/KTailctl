#include "receive_job.hpp"

#include <KJob>
#include <QString>
#include <algorithm>

namespace Taildrop
{
ReceiveJob::ReceiveJob(const QString &fileName, qint64 fileSize, QObject *parent)
    : Job(parent)
    , mFileSize(fileSize)
{
    setCurrentFileName(fileName);
}

void ReceiveJob::start()
{
    // The receiver thread does the copying, there is nothing to launch here.
    setTotalAmount(KJob::Bytes, static_cast<qulonglong>(mFileSize));
}

void ReceiveJob::setBytesReceived(qint64 num_bytes)
{
    const auto bytes = static_cast<qulonglong>(std::clamp<qint64>(num_bytes, 0, mFileSize));
    if (isFinished() || bytes == processedAmount(KJob::Bytes)) {
        return;
    }
    setProcessedAmount(KJob::Bytes, bytes);
    Q_EMIT progressChanged();
}

void ReceiveJob::succeed()
{
    if (isFinished()) {
        return;
    }
    setBytesReceived(mFileSize);
    emitResult();
}

void ReceiveJob::failReceive(const QString &errorMessage)
{
    if (isFinished()) {
        return;
    }
    fail(tr("Failed to receive %1: %2").arg(currentFileName(), errorMessage), errorMessage);
}

void ReceiveJob::abort()
{
    if (isFinished()) {
        return;
    }
    // Not kill(): without doKill() it does nothing.
    setError(KJob::KilledJobError);
    emitResult();
}

auto ReceiveJob::fileSize() const noexcept -> qint64
{
    return mFileSize;
}
} // namespace Taildrop
