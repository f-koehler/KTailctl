#ifndef KTAILCTL_TRAY_MENU_UTIL_HPP
#define KTAILCTL_TRAY_MENU_UTIL_HPP

#include <QAbstractItemModel>
#include <QAction>
#include <QActionGroup>
#include <QHash>
#include <QIcon>
#include <QList>
#include <QMenu>
#include <QModelIndex>
#include <QObject>
#include <QPersistentModelIndex>
#include <QString>
#include <QTimer>
#include <QtDebug>

#include <functional>

/**
 * Creates single-shot timer, owned by `menu`, that invokes `rebuild` on the menu.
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
 * Shows entries as radio items in `menu`, with the current entry checked, or a disabled placeholder (`emptyText`) if there are none.
 * The list manages `menu` entirely, so it must not contain any other actions.
 *
 * `sync()` updates the actions in place instead of recreating them. Tray hosts address menu items by DBusMenu ids, which belong to the QAction,
 * so a click on an item whose action was deleted is silently dropped.
 *
 * Clicking the current entry does nothing, clicking any other entry calls `onActivate`. The check mark only moves in `sync()`, so call it again
 * after `onActivate`, even if the activation failed.
 *
 * Entry ids must be unique, a repeated id is ignored. The list can't be copied or moved, because the actions refer to it, and must not outlive `menu`.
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
    ExclusiveActionList(const ExclusiveActionList &) = delete;
    ExclusiveActionList(ExclusiveActionList &&) = delete;
    auto operator=(const ExclusiveActionList &) -> ExclusiveActionList & = delete;
    auto operator=(ExclusiveActionList &&) -> ExclusiveActionList & = delete;
    ~ExclusiveActionList() = default;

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
