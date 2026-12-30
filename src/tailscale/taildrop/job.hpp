#ifndef KTAILCTL_TAILSCALE_TAILDROP_JOB_HPP
#define KTAILCTL_TAILSCALE_TAILDROP_JOB_HPP

#include <KJob>
#include <QObject>
#include <QString>
#include <qchar.h>
#include <qtmetamacros.h>

namespace Taildrop
{
[[nodiscard]] auto nextJobId() -> quint64;

class Job : public KJob
{
    Q_OBJECT
    /// Name of the file being transferred, or of the last one once all are done.
    Q_PROPERTY(QString currentFileName READ currentFileName NOTIFY progressChanged FINAL)
    /// Fraction of the bytes of all files that was sent so far, from 0.0 to 1.0.
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged FINAL)
    /// Whether the transfer stopped with an error. Cancelling is not a failure.
    Q_PROPERTY(bool failed READ failed NOTIFY failedChanged FINAL)
    /// What went wrong, empty unless the job failed.
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY failedChanged FINAL)

public:
    explicit Job(QObject *parent = nullptr);
    ~Job() override = default;
    Job(const Job &) = delete;
    Job(Job &&) = delete;
    auto operator=(const Job &) -> Job & = delete;
    auto operator=(Job &&) -> Job & = delete;

    /// Dismisses a job, emits dismissed() if it is a failed job
    Q_INVOKABLE void dismiss();

    [[nodiscard]] auto currentFileName() const noexcept -> const QString &;
    [[nodiscard]] auto progress() const -> double;
    [[nodiscard]] auto failed() const -> bool;
    [[nodiscard]] auto errorMessage() const noexcept -> const QString &;

Q_SIGNALS:
    /// Emitted on progress changes.
    void progressChanged();

    /// Emitted when a job fails.
    void failedChanged();

    /// Emitted by dismiss() for failed jobs.
    void dismissed();

protected:
    void setCurrentFileName(const QString &name);
    void fail(const QString &errorText, const QString &errorMessage);

private:
    QString mCurrentFileName;
    QString mErrorMessage;
};
} // namespace Taildrop

#endif
