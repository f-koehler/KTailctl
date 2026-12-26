#include "tray_menu_util.hpp"
#include <QAbstractItemModel>
#include <QAction>
#include <QHash>
#include <QList>
#include <QObject>
#include <QTimer>
#include <qobject.h>

ExclusiveActionList::ExclusiveActionList(QMenu *menu, const QString &emptyText, Activate onActivate)
    : mMenu(menu)
    , mGroup(new QActionGroup(menu))
    , mEmptyAction(new QAction(emptyText, menu))
    , mOnActivate(std::move(onActivate))
{
    mGroup->setExclusionPolicy(QActionGroup::ExclusionPolicy::Exclusive);
    mEmptyAction->setEnabled(false);
}

void ExclusiveActionList::sync(const QList<ExclusiveActionList::Entry> &entries, const QString &currentId)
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
        action->deleteLater();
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

auto ExclusiveActionList::createAction(const QString &id) -> QAction *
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

void ExclusiveActionList::updateChecked() const
{
    for (auto it = mActions.cbegin(); it != mActions.cend(); ++it) {
        it.value()->setChecked(it.key() == mCurrentId);
    }
}
