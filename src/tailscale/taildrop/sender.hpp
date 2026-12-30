#ifndef KTAILCTL_TAILSCALE_TAILDROP_SENDER_HPP
#define KTAILCTL_TAILSCALE_TAILDROP_SENDER_HPP

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QtQmlIntegration/qqmlintegration.h>
#include <qtmetamacros.h>

#include "property_list_model.hpp"
#include "send_job.hpp"

namespace Taildrop
{
using SendJobModelBase = PropertyListModel<SendJob, PropertyListModelOwnership::External>;

/// The running jobs for the UI, with the properties of SendJob as roles. Rows are removed once a job is finished, except for failed jobs: they stay
/// until they are dismissed.
class SendJobModel : public SendJobModelBase
{
    Q_OBJECT
    QML_ANONYMOUS
public:
    using SendJobModelBase::SendJobModelBase;
};

/**
 * Entry point for sending files via Taildrop.
 *
 * Creates and starts a SendJob per request, keeps track of the running jobs and notifies the user once a job finishes. The running jobs, including
 * their progress, and the failed ones that were not dismissed yet are available to the UI as jobModel().
 */
class Sender : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(TaildropSender)
    QML_UNCREATABLE("Access the TaildropSender via Tailscale.taildropSender")

    Q_PROPERTY(int activeJobCount READ activeJobCount NOTIFY activeJobCountChanged)
    Q_PROPERTY(Taildrop::SendJobModel *jobModel READ jobModel CONSTANT FINAL)

public:
    explicit Sender(QObject *parent = nullptr);
    /// Cancels all running transfers, so they do not keep the worker threads (and thus application shutdown) busy.
    ~Sender() override;
    Sender(const Sender &) = delete;
    Sender(Sender &&) = delete;
    auto operator=(const Sender &) -> Sender & = delete;
    auto operator=(Sender &&) -> Sender & = delete;

    /// Send local files to the peer with the given stable node ID. peerName is only used for display purposes.
    auto sendFiles(const QString &peerId, const QString &peerName, const QStringList &files) -> SendJob *;

    /// QML-friendly overload of sendFiles() taking (local) file URLs as returned by a FileDialog.
    Q_INVOKABLE void sendFileUrls(const QString &peerId, const QString &peerName, const QList<QUrl> &urls);

    /// Currently running jobs, oldest first.
    [[nodiscard]] auto jobs() const -> QList<SendJob *>;
    [[nodiscard]] auto activeJobCount() const -> int;
    [[nodiscard]] auto jobModel() const noexcept -> SendJobModel *
    {
        return mJobModel;
    }

Q_SIGNALS:
    void jobAdded(Taildrop::SendJob *job);
    void jobFinished(Taildrop::SendJob *job);
    void activeJobCountChanged();

private:
    void onJobResult(SendJob *job);

    QList<QPointer<SendJob>> mJobs;
    SendJobModel *mJobModel;
};
} // namespace Taildrop

#endif
