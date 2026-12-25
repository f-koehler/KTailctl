#ifndef KTAILCTL_STATUS_NOTIFIER_HPP
#define KTAILCTL_STATUS_NOTIFIER_HPP

#include <QObject>
#include <qtmetamacros.h>

#include "online_tracker.hpp"
#include "status.hpp"

// Shows a desktop notification when Tailscale goes online or offline.
class StatusNotifier : public QObject
{
    Q_OBJECT

public:
    explicit StatusNotifier(Status *status, QObject *parent = nullptr);

private:
    void onStatusChanged();

    Status *mStatus;
    OnlineTracker mTracker;
};

#endif // KTAILCTL_STATUS_NOTIFIER_HPP
