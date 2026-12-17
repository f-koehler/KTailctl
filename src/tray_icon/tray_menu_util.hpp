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
#include <utility>

namespace TrayMenuUtil
{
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

    ExclusiveActionList(QMenu *menu, QString emptyText, Activate onActivate)
        : mMenu(menu)
        , mGroup(new QActionGroup(menu))
        , mEmptyAction(new QAction(std::move(emptyText), menu))
        , mOnActivate(std::move(onActivate))
    {
        mGroup->setExclusionPolicy(QActionGroup::ExclusionPolicy::Exclusive);
        mEmptyAction->setEnabled(false);
    }

    void sync(const QList<Entry> &entries, const QString &currentId)
    {
        mCurrentId = currentId;

        QHash<QString, QAction *> stale = std::exchange(mActions, {});
        QList<QAction *> ordered;
        for (const Entry &entry : entries) {
            QAction *action = stale.take(entry.id);
            if (action == nullptr) {
                action = createAction(entry.id);
            }
            if (action->text() != entry.text) {
                action->setText(entry.text);
            }
            if (action->icon().cacheKey() != entry.icon.cacheKey()) {
                action->setIcon(entry.icon);
            }
            mActions.insert(entry.id, action);
            ordered.append(action);
        }
        for (QAction *action : std::as_const(stale)) {
            mMenu->removeAction(action);
            delete action;
        }
        if (ordered.isEmpty()) {
            ordered.append(mEmptyAction);
        }

        // Re-insert only actions that are out of place, so an unchanged list keeps every item (and its id) untouched.
        for (qsizetype i = 0; i < ordered.size(); ++i) {
            const QList<QAction *> present = mMenu->actions();
            if (present.value(i) != ordered.at(i)) {
                mMenu->insertAction(present.value(i), ordered.at(i));
            }
        }
        const QList<QAction *> present = mMenu->actions();
        for (qsizetype i = ordered.size(); i < present.size(); ++i) {
            mMenu->removeAction(present.at(i));
        }

        updateChecked();
    }

    [[nodiscard]] auto action(const QString &id) const -> QAction *
    {
        return mActions.value(id);
    }

private:
    auto createAction(const QString &id) -> QAction *
    {
        auto *action = new QAction(mMenu);
        action->setCheckable(true);
        mGroup->addAction(action);
        QObject::connect(action, &QAction::triggered, mMenu, [this, id] {
            if (id == mCurrentId) {
                updateChecked();
                return;
            }
            mOnActivate(id);
        });
        return action;
    }

    void updateChecked()
    {
        for (auto it = mActions.cbegin(); it != mActions.cend(); ++it) {
            it.value()->setChecked(it.key() == mCurrentId);
        }
    }

    QMenu *mMenu;
    QActionGroup *mGroup;
    QAction *mEmptyAction;
    Activate mOnActivate;
    QString mCurrentId;
    QHash<QString, QAction *> mActions;
};
} // namespace TrayMenuUtil

#endif // KTAILCTL_TRAY_MENU_UTIL_HPP
