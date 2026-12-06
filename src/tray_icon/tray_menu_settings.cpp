#include "tray_menu_settings.hpp"

#include <QIcon>
#include <QString>
#include <QStringLiteral>
#include <QTimer>
#include <utility>

#include "preferences.hpp"
#include "tailscale.hpp"

namespace
{
// Preferences::_set_preference() refreshes the preferences 200 ms after a change; resync a bit later so an item whose change was rejected (and therefore
// never emits a change signal) does not stay in the wrong state.
constexpr int resync_delay_ms = 500;

/// Adds a checkable item whose state is written to the preferences through `setter` when the user toggles it.
/// `triggered` is only emitted on user interaction, so `updateChecked` does not feed back into the preferences.
template<typename Setter>
auto addToggle(TrayMenuSettings *menu, const QIcon &icon, const QString &text, Setter setter) -> QAction *
{
    QAction *action = menu->addAction(icon, text);
    action->setCheckable(true);
    QObject::connect(action, &QAction::triggered, menu, [menu, setter = std::move(setter)](bool checked) {
        setter(checked);
        QTimer::singleShot(resync_delay_ms, menu, &TrayMenuSettings::updateChecked);
    });
    return action;
}
} // anonymous namespace

// The menu is built once; only the checked state changes afterwards. DBusMenu hosts (e.g. the GNOME AppIndicator extension) never open an empty
// submenu and close submenus whose items get recreated, so the items must stay stable.
TrayMenuSettings::TrayMenuSettings(Tailscale *tailscale, QWidget *parent)
    : QMenu(QStringLiteral("Settings"), parent)
    , mTailscale(tailscale)
{
    setIcon(QIcon::fromTheme(QStringLiteral("configure")));

    const Preferences *prefs = mTailscale->preferences();
    mActionSsh = addToggle(this, QIcon::fromTheme(QStringLiteral("utilities-terminal")), QStringLiteral("SSH"), [prefs](bool checked) {
        prefs->setRunSSH(checked);
    });
    mActionShieldsUp = addToggle(this, QIcon::fromTheme(QStringLiteral("security-high")), QStringLiteral("Shields up"), [prefs](bool checked) {
        prefs->setShieldsUp(checked);
    });
    mActionAcceptDns = addToggle(this, QIcon::fromTheme(QStringLiteral("network-server")), QStringLiteral("Accept DNS"), [prefs](bool checked) {
        prefs->setCorpDns(checked);
    });
    mActionAcceptRoutes = addToggle(this, QIcon::fromTheme(QStringLiteral("network-wired")), QStringLiteral("Accept routes"), [prefs](bool checked) {
        prefs->setRouteAll(checked);
    });
    mActionAllowLan = addToggle(this, QIcon::fromTheme(QStringLiteral("network-workgroup")), QStringLiteral("Allow LAN access"), [prefs](bool checked) {
        prefs->setExitNodeAllowLanAccess(checked);
    });

    connect(prefs, &Preferences::runSSHChanged, this, &TrayMenuSettings::updateChecked);
    connect(prefs, &Preferences::shieldsUpChanged, this, &TrayMenuSettings::updateChecked);
    connect(prefs, &Preferences::corpDnsChanged, this, &TrayMenuSettings::updateChecked);
    connect(prefs, &Preferences::routeAllChanged, this, &TrayMenuSettings::updateChecked);
    connect(prefs, &Preferences::exitNodeAllowLanAccessChanged, this, &TrayMenuSettings::updateChecked);

    updateChecked();
}

void TrayMenuSettings::updateChecked()
{
    const Preferences *prefs = mTailscale->preferences();
    mActionSsh->setChecked(prefs->runSSH());
    mActionShieldsUp->setChecked(prefs->shieldsUp());
    mActionAcceptDns->setChecked(prefs->corpDns());
    mActionAcceptRoutes->setChecked(prefs->routeAll());
    mActionAllowLan->setChecked(prefs->exitNodeAllowLanAccess());
}
