#ifndef KTAILCTL_TAILSCALE_TAILDROP_TAILDROP_RECEIVE_JOB_HPP
#define KTAILCTL_TAILSCALE_TAILDROP_TAILDROP_RECEIVE_JOB_HPP

#include "taildrop_job.hpp"
#include <qchar.h>
#include <qtmetamacros.h>
#include <qtypes.h>

namespace Taildrop
{
struct ReceiveJobState;
}

class TaildropReceiveJob : public TaildropJob
{
    Q_OBJECT
    Q_PROPERTY(qint64 fileSize READ fileSize CONSTANT FINAL)
    Q_PROPERTY(QString filePath READ filePath NOTIFY phaseChanged FINAL)
    Q_PROPERTY(Phase phase READ phase NOTIFY phaseChanged FINAL)

public:
    enum class Phase : quint8 {
        Saving,
        Done
    };
    Q_ENUM(Phase);

    TaildropReceiveJob(const QString &fileName, qint64 fileSize, QObject *parent = nullptr);

    void start() override;

    void setBytesReceived(qint64 num_bytes);
    void succeed(const QString &filePath);
    void failReceive(const QString &errorMessage);
    void abort();

    [[nodiscard]] auto fileSize() const noexcept -> qint64;
    [[nodiscard]] auto filePath() const noexcept -> const QString &;
    [[nodiscard]] auto phase() const noexcept -> Phase;

Q_SIGNALS:
    void phaseChanged();

private:
    qint64 mFileSize;
    QString mFilePath;
    Phase mPhase = Phase::Saving;
};

#endif
