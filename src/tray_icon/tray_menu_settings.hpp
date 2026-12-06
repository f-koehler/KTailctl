#ifndef KTAILCTL_TRAY_MENU_SETTINGS_HPP
#define KTAILCTL_TRAY_MENU_SETTINGS_HPP

#include <QAction>
#include <QMenu>
#include <QWidget>
#include <qtmetamacros.h>

#include "tailscale/tailscale.hpp"

/// Submenu exposing a few frequently used Tailscale preferences as checkable items.
class TrayMenuSettings : public QMenu
{
    Q_OBJECT

    Tailscale *mTailscale;
    QAction *mActionSsh;
    QAction *mActionShieldsUp;
    QAction *mActionAcceptDns;
    QAction *mActionAcceptRoutes;
    QAction *mActionAllowLan;

public:
    explicit TrayMenuSettings(Tailscale *tailscale, QWidget *parent = nullptr);

    /// Synchronizes the checked state of all items with the current preferences.
    Q_SLOT Q_INVOKABLE void updateChecked();
};

#endif // KTAILCTL_TRAY_MENU_SETTINGS_HPP
