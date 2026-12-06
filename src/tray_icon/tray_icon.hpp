#ifndef KTAILCTL_TRAY_ICON_HPP
#define KTAILCTL_TRAY_ICON_HPP

#include <QAction>
#include <QMenu>
#include <QObject>
#include <QSystemTrayIcon>
#include <qtmetamacros.h>

#include "./tray_menu_accounts.hpp"
#include "./tray_menu_exit_nodes.hpp"
#include "./tray_menu_peers.hpp"
#include "./tray_menu_self.hpp"
#include "./tray_menu_settings.hpp"
#include "tailscale.hpp"

class TrayIcon : public QSystemTrayIcon
{
    Q_OBJECT

    Tailscale *mTailscale;
    QMenu *mContextMenu;
    TrayMenuAccounts *mMenuAccounts;
    TrayMenuSelf *mMenuSelf;
    TrayMenuPeers *mMenuPeers;
    TrayMenuExitNodes *mMenuExitNodes;
    TrayMenuSettings *mMenuSettings;
    QAction *mActionShow;
    QAction *mActionStart;
    QAction *mActionStop;
    QAction *mActionQuit;

Q_SIGNALS:
    void showWindow();
    void quitRequested();

public:
    explicit TrayIcon(Tailscale *tailscale, QObject *parent = nullptr);

    Q_INVOKABLE void updateIcon();
    Q_INVOKABLE void updateTooltip();
};

#endif // KTAILCTL_TRAY_ICON_HPP
