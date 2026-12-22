#ifndef KTAILCTL_TAILDROP_SEND_JOB_HPP
#define KTAILCTL_TAILDROP_SEND_JOB_HPP

#include <KJob>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <memory>
#include <qtmetamacros.h>
#include <qtypes.h>

namespace Taildrop
{
struct SendJobState;
}

/**
 * Sends one or more local files to a single peer via Taildrop.
 *
 * The files are transferred one after another on a ThreadWeaver worker thread, since each transfer is a blocking call into the Go wrapper. Progress is
 * reported through the regular KJob API: the total/processed amounts in KJob::Bytes and KJob::Files, percent() (based on bytes), description() and
 * infoMessage(). This makes it straightforward to register the job with a KJobTrackerInterface (e.g. KUiServerV2JobTracker for Plasma's progress
 * notifications) or to show it in our own UI later on.
 *
 * Killing the job cancels the running transfer. Like every KJob, it deletes itself after emitting result() unless setAutoDelete(false) was called. The one
 * exception is a job that failed, which stays around until it is dismissed with dismiss().
 */
class TaildropSendJob : public KJob
{
    Q_OBJECT

    Q_PROPERTY(QString peerId READ peerId CONSTANT FINAL)
    Q_PROPERTY(int fileCount READ fileCount CONSTANT FINAL)
    /// Number of files that were sent completely so far; the file being transferred right now is the (filesSent + 1)th.
    Q_PROPERTY(int filesSent READ filesSent NOTIFY progressChanged FINAL)
    /// Name of the file being transferred, or of the last one once all are done.
    Q_PROPERTY(QString currentFileName READ currentFileName NOTIFY progressChanged FINAL)
    /// Fraction of the bytes of all files that was sent so far, from 0.0 to 1.0.
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged FINAL)
    /// Whether the transfer stopped with an error. Cancelling is not a failure.
    Q_PROPERTY(bool failed READ failed NOTIFY failedChanged FINAL)
    /// What went wrong, empty unless the job failed.
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY failedChanged FINAL)

public:
    /// Interval in which progress is pulled from the worker thread and published via the KJob API.
    static constexpr int ProgressIntervalMs = 250;

    TaildropSendJob(QString peerId, QString peerName, QStringList files, QObject *parent = nullptr);
    ~TaildropSendJob() override;
    TaildropSendJob(const TaildropSendJob &) = delete;
    TaildropSendJob(TaildropSendJob &&) = delete;
    auto operator=(const TaildropSendJob &) -> TaildropSendJob & = delete;
    auto operator=(TaildropSendJob &&) -> TaildropSendJob & = delete;

    void start() override;

    /// Cancels the transfer, for the UI. In contrast to kill(KJob::Quietly), which silently tears a job down, this still emits result() (with
    /// KJob::KilledJobError), so that the TaildropSender notices that the job is gone. Does nothing if the job is already finished.
    Q_INVOKABLE void cancel();

    /// Dismisses a failed job.
    Q_INVOKABLE void dismiss();

    [[nodiscard]] auto peerId() const noexcept -> const QString &
    {
        return mPeerId;
    }
    [[nodiscard]] auto peerName() const noexcept -> const QString &
    {
        return mPeerName;
    }
    [[nodiscard]] auto files() const noexcept -> const QStringList &
    {
        return mFiles;
    }
    [[nodiscard]] auto fileCount() const noexcept -> int
    {
        return static_cast<int>(mFiles.size());
    }
    /// Number of files that were sent successfully so far.
    [[nodiscard]] auto filesSent() const noexcept -> int
    {
        return static_cast<int>(mFilesSent);
    }
    [[nodiscard]] auto currentFileName() const noexcept -> const QString &
    {
        return mCurrentFileName;
    }
    [[nodiscard]] auto progress() const -> double
    {
        const qulonglong total = totalAmount(KJob::Bytes);
        return total > 0 ? static_cast<double>(processedAmount(KJob::Bytes)) / static_cast<double>(total) : 0.0;
    }
    [[nodiscard]] auto failed() const -> bool
    {
        return error() != KJob::NoError && error() != KJob::KilledJobError;
    }
    [[nodiscard]] auto errorMessage() const noexcept -> const QString &
    {
        return mErrorMessage;
    }

Q_SIGNALS:
    /// Emitted when the file counter, the current file or the number of sent bytes changed.
    void progressChanged();
    /// Emitted when the job failed, right before result().
    void failedChanged();
    /// Emitted by dismiss(). The receiver is expected to drop the job and delete it.
    void dismissed();

protected:
    auto doKill() -> bool override;

private:
    void updateProgress();
    void onWorkerFinished(qsizetype filesSent, const QString &errorMessage);

    QString mPeerId;
    QString mPeerName;
    QStringList mFiles;
    QList<qint64> mFileSizes;
    QString mCurrentFileName;
    QString mErrorMessage;
    qsizetype mFilesSent = 0;
    qsizetype mLastReportedFile = -1;
    bool mWorkerStarted = false;
    QTimer *mProgressTimer;
    std::shared_ptr<Taildrop::SendJobState> mState;
};

#endif // KTAILCTL_TAILDROP_SEND_JOB_HPP
