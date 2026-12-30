#ifndef KTAILCTL_TAILSCALE_TAILDROP_RECEIVE_JOB_HPP
#define KTAILCTL_TAILSCALE_TAILDROP_RECEIVE_JOB_HPP

#include "job.hpp"
#include <qchar.h>
#include <qtmetamacros.h>
#include <qtypes.h>

namespace Taildrop
{
struct ReceiveJobState;

class ReceiveJob : public Job
{
    Q_OBJECT
    Q_PROPERTY(qint64 fileSize READ fileSize CONSTANT FINAL)

public:
    ReceiveJob(const QString &fileName, qint64 fileSize, QObject *parent = nullptr);

    void start() override;

    void setBytesReceived(qint64 num_bytes);
    void succeed();
    void failReceive(const QString &errorMessage);
    void abort();

    [[nodiscard]] auto fileSize() const noexcept -> qint64;

private:
    qint64 mFileSize;
};
} // namespace Taildrop

#endif
