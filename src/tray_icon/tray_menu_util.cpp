#include "tray_menu_util.hpp"
#include <QAction>
#include <QHash>
#include <QList>
#include <QObject>
#include <qtypes.h>
#include <utility>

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
        if (mActions.contains(entry.id)) {
            continue; // repeated id: the first entry wins
        }
        QAction *entryAction = stale.take(entry.id);
        if (entryAction == nullptr) {
            entryAction = createAction(entry.id);
        }
        if (entryAction->text() != entry.text) {
            entryAction->setText(entry.text);
        }
        if (entryAction->icon().cacheKey() != entry.icon.cacheKey()) {
            entryAction->setIcon(entry.icon);
        }
        mActions.insert(entry.id, entryAction);
        ordered.append(entryAction);
    }
    for (QAction *staleAction : std::as_const(stale)) {
        mMenu->removeAction(staleAction);
        staleAction->deleteLater();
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
    auto *newAction = new QAction(mMenu);
    newAction->setCheckable(true);
    mGroup->addAction(newAction);
    QObject::connect(newAction, &QAction::triggered, mMenu, [this, id] {
        if (id == mCurrentId) {
            updateChecked();
            return;
        }
        mOnActivate(id);
    });
    return newAction;
}

void ExclusiveActionList::updateChecked() const
{
    for (auto it = mActions.cbegin(); it != mActions.cend(); ++it) {
        it.value()->setChecked(it.key() == mCurrentId);
    }
}
