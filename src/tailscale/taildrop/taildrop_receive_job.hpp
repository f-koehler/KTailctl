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

public:
    TaildropReceiveJob(const QString &fileName, qint64 fileSize, QObject *parent = nullptr);

    void start() override;

    void setBytesReceived(qint64 num_bytes);
    void succeed();
    void failReceive(const QString &errorMessage);
    void abort();

    [[nodiscard]] auto fileSize() const noexcept -> qint64;

private:
    qint64 mFileSize;
};

#endif
