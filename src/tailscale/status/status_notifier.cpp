#include "status_notifier.hpp"

#include <KNotification>
#include <QObject>
#include <QString>
#include <QStringLiteral>

#include "ktailctl_config.h"
#include "online_tracker.hpp"
#include "status.hpp"

StatusNotifier::StatusNotifier(Status *status, QObject *parent)
    : QObject(parent)
    , mStatus(status)
{
    mTracker.update(mStatus->backendState(), mStatus->daemonRunning());

    connect(mStatus, &Status::backendStateChanged, this, &StatusNotifier::onStatusChanged);
    connect(mStatus, &Status::daemonRunningChanged, this, &StatusNotifier::onStatusChanged);
}

void StatusNotifier::onStatusChanged()
{
    using enum OnlineTracker::Change;

    if (!Config::self()->notificationTailscaleStatus()) {
        return;
    }

    switch (mTracker.update(mStatus->backendState(), mStatus->daemonRunning())) {
    case WentOnline:
        KNotification::event(QStringLiteral("tailscale-up"), tr("Tailscale"), tr("Tailscale is now online"), QStringLiteral("network-connect"));
        break;
    case WentOffline:
        KNotification::event(QStringLiteral("tailscale-down"), tr("Tailscale"), tr("Tailscale is now offline"), QStringLiteral("network-disconnect"));
        break;
    case None:
        break;
    }
}
