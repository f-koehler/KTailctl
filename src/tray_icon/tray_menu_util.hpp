#ifndef KTAILCTL_TRAY_MENU_UTIL_HPP
#define KTAILCTL_TRAY_MENU_UTIL_HPP

#include <QAbstractItemModel>
#include <QAction>
#include <QActionGroup>
#include <QHash>
#include <QIcon>
#include <QList>
#include <QMenu>
#include <QObject>
#include <QString>
#include <QTimer>

#include <functional>

/**
 * Creates a coalescing, single-shot timer (owned by `menu`) that invokes `rebuild` on the menu.
 *
 * Tray menus must be populated *before* they are shown and must not be modified while they are open: DBusMenu hosts such as the GNOME AppIndicator
 * extension never open an empty submenu, and rebuilding items in response to `aboutToShow` makes them recreate the submenu with new ids, which closes it again.
 * Menus are therefore rebuilt whenever their underlying data changes instead.
 */
template<typename Fn>
auto makeRebuildTimer(QMenu *menu, Fn rebuild) -> QTimer *
{
    auto *timer = new QTimer(menu);
    timer->setSingleShot(true);
    timer->setInterval(0);
    QObject::connect(timer, &QTimer::timeout, menu, rebuild);
    return timer;
}

/// Schedules `timer` whenever the contents of `model` change.
inline void rebuildOnModelChange(const QAbstractItemModel *model, QTimer *timer)
{
    const auto schedule = [timer] {
        timer->start();
    };
    QObject::connect(model, &QAbstractItemModel::modelReset, timer, schedule);
    QObject::connect(model, &QAbstractItemModel::layoutChanged, timer, schedule);
    QObject::connect(model, &QAbstractItemModel::rowsInserted, timer, schedule);
    QObject::connect(model, &QAbstractItemModel::rowsRemoved, timer, schedule);
    QObject::connect(model, &QAbstractItemModel::rowsMoved, timer, schedule);
    QObject::connect(model, &QAbstractItemModel::dataChanged, timer, schedule);
}

/**
 * A list of mutually exclusive, checkable actions in `menu` (which it owns entirely), one per entry, of which the entry with the current id is checked.
 *
 * `sync()` updates the actions in place rather than recreating them: tray hosts address items by DBusMenu ids, which belong to the QAction, so recreating
 * them would leave a menu the host already shows pointing at ids that no longer exist, and clicks on it would be silently dropped. Triggering the current
 * entry does nothing and keeps it checked; triggering another entry calls `onActivate`. The current id is the one given to the latest `sync()` call, so
 * call `sync()` again after activation (successful or not) to show the real state.
 */
class ExclusiveActionList
{
public:
    struct Entry {
        QString id;
        QString text;
        QIcon icon;
    };
    using Activate = std::function<void(const QString &id)>;

    ExclusiveActionList(QMenu *menu, const QString &emptyText, Activate onActivate);

    void sync(const QList<Entry> &entries, const QString &currentId);

    [[nodiscard]] auto action(const QString &id) const -> QAction *
    {
        return mActions.value(id);
    }

private:
    auto createAction(const QString &id) -> QAction *;

    void updateChecked() const;

    QMenu *mMenu;
    QActionGroup *mGroup;
    QAction *mEmptyAction;
    Activate mOnActivate;
    QString mCurrentId;
    QHash<QString, QAction *> mActions;
};

#endif // KTAILCTL_TRAY_MENU_UTIL_HPP
