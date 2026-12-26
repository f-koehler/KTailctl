#include "tray_icon/tray_menu_util.hpp"
#include <QAction>
#include <QMenu>
#include <QObject>
#include <QStringList>
#include <QTest>
#include <memory>

namespace
{

using Entry = ExclusiveActionList::Entry;

const QList<Entry> twoEntries{
    {.id = QStringLiteral("home"), .text = QStringLiteral("home"), .icon = {}},
    {.id = QStringLiteral("work"), .text = QStringLiteral("work"), .icon = {}},
};

auto makeEntry(const QString &name) -> Entry
{
    return {.id = name, .text = name, .icon = {}};
}

class TestExclusiveActionList : public QObject
{
    Q_OBJECT

    std::unique_ptr<QMenu> mMenu;
    std::unique_ptr<ExclusiveActionList> mList;
    QStringList mActivated;

private Q_SLOTS:
    void init()
    {
        mActivated.clear();
        mMenu = std::make_unique<QMenu>();
        mList = std::make_unique<ExclusiveActionList>(mMenu.get(), QStringLiteral("No accounts"), [this](const QString &id) {
            mActivated.append(id);
        });
    }

    // Ids table under entry switch
    void actionsSurviveCurrentIdChange()
    {
        mList->sync(twoEntries, QStringLiteral("home"));
        QAction *home = mList->action(QStringLiteral("home"));
        QAction *work = mList->action(QStringLiteral("work"));

        mList->sync(twoEntries, QStringLiteral("work"));

        QCOMPARE(mList->action(QStringLiteral("home")), home);
        QCOMPARE(mList->action(QStringLiteral("work")), work);
        QCOMPARE(mMenu->actions(), (QList<QAction *>{home, work}));
        QVERIFY(!home->isChecked());
        QVERIFY(work->isChecked());
    }

    // Clicking the current entry must neither uncheck it nor activate anything.
    void triggeringCurrentKeepsItChecked()
    {
        mList->sync(twoEntries, QStringLiteral("home"));

        mList->action(QStringLiteral("home"))->trigger();

        QVERIFY(mList->action(QStringLiteral("home"))->isChecked());
        QVERIFY(!mList->action(QStringLiteral("work"))->isChecked());
        QVERIFY(mActivated.isEmpty());
    }

    void triggeringOtherActivatesIt()
    {
        mList->sync(twoEntries, QStringLiteral("home"));

        mList->action(QStringLiteral("work"))->trigger();

        QCOMPARE(mActivated, QStringList{QStringLiteral("work")});
    }

    // Which entry is current is decided when the action is triggered, not when it was created.
    void triggeringFormerCurrentAfterChangeActivatesIt()
    {
        mList->sync(twoEntries, QStringLiteral("home"));
        mList->sync(twoEntries, QStringLiteral("work"));

        mList->action(QStringLiteral("home"))->trigger();

        QCOMPARE(mActivated, QStringList{QStringLiteral("home")});
    }

    void syncRestoresCheckAfterFailedActivation()
    {
        mList->sync(twoEntries, QStringLiteral("home"));
        mList->action(QStringLiteral("work"))->trigger();

        mList->sync(twoEntries, QStringLiteral("home"));

        QVERIFY(mList->action(QStringLiteral("home"))->isChecked());
        QVERIFY(!mList->action(QStringLiteral("work"))->isChecked());
    }

    void removedEntriesAreDroppedAndTextUpdated()
    {
        mList->sync(twoEntries, QStringLiteral("home"));
        QAction *home = mList->action(QStringLiteral("home"));

        mList->sync({{.id = QStringLiteral("home"), .text = QStringLiteral("renamed"), .icon = {}}}, QStringLiteral("home"));

        QCOMPARE(mList->action(QStringLiteral("home")), home);
        QCOMPARE(home->text(), QStringLiteral("renamed"));
        QCOMPARE(mList->action(QStringLiteral("work")), nullptr);
        QCOMPARE(mMenu->actions(), QList<QAction *>{home});
    }

    void reorderingKeepsActions()
    {
        mList->sync({makeEntry(QStringLiteral("home")), makeEntry(QStringLiteral("work")), makeEntry(QStringLiteral("lab"))}, QStringLiteral("home"));
        QAction *home = mList->action(QStringLiteral("home"));
        QAction *work = mList->action(QStringLiteral("work"));
        QAction *lab = mList->action(QStringLiteral("lab"));

        mList->sync({makeEntry(QStringLiteral("lab")), makeEntry(QStringLiteral("home")), makeEntry(QStringLiteral("work"))}, QStringLiteral("home"));

        QCOMPARE(mMenu->actions(), (QList<QAction *>{lab, home, work}));
        QCOMPARE(mList->action(QStringLiteral("home")), home);
        QCOMPARE(mList->action(QStringLiteral("work")), work);
        QCOMPARE(mList->action(QStringLiteral("lab")), lab);
        QVERIFY(home->isChecked());
        QVERIFY(!work->isChecked());
        QVERIFY(!lab->isChecked());
    }

    void insertingInTheMiddleKeepsOtherActions()
    {
        mList->sync({makeEntry(QStringLiteral("home")), makeEntry(QStringLiteral("lab"))}, QStringLiteral("lab"));
        QAction *home = mList->action(QStringLiteral("home"));
        QAction *lab = mList->action(QStringLiteral("lab"));

        mList->sync({makeEntry(QStringLiteral("home")), makeEntry(QStringLiteral("work")), makeEntry(QStringLiteral("lab"))}, QStringLiteral("lab"));

        QAction *work = mList->action(QStringLiteral("work"));
        QVERIFY(work != nullptr);
        QCOMPARE(mMenu->actions(), (QList<QAction *>{home, work, lab}));
        QCOMPARE(mList->action(QStringLiteral("home")), home);
        QCOMPARE(mList->action(QStringLiteral("lab")), lab);
        QVERIFY(lab->isChecked());
        QVERIFY(!home->isChecked());
        QVERIFY(!work->isChecked());
    }

    void removingTheCurrentEntryMovesTheCheckMark()
    {
        mList->sync(twoEntries, QStringLiteral("home"));
        QAction *work = mList->action(QStringLiteral("work"));

        mList->sync({makeEntry(QStringLiteral("work")), makeEntry(QStringLiteral("lab"))}, QStringLiteral("work"));

        QAction *lab = mList->action(QStringLiteral("lab"));
        QCOMPARE(mList->action(QStringLiteral("home")), nullptr);
        QCOMPARE(mMenu->actions(), (QList<QAction *>{work, lab}));
        QVERIFY(work->isChecked());
        QVERIFY(!lab->isChecked());
    }

    // A current id that matches no entry (e.g. while the profile list is being refreshed) must not leave a stale check mark.
    void currentOutsideTheListChecksNothing()
    {
        mList->sync(twoEntries, QStringLiteral("home"));

        mList->sync(twoEntries, QStringLiteral("gone"));

        QVERIFY(!mList->action(QStringLiteral("home"))->isChecked());
        QVERIFY(!mList->action(QStringLiteral("work"))->isChecked());
    }

    // Ids are meant to be unique. If one is repeated anyway, the later entry is ignored instead of leaving an orphaned action behind.
    void repeatedIdsAreIgnored()
    {
        mList->sync({makeEntry(QStringLiteral("home"))}, QStringLiteral("home"));
        QAction *home = mList->action(QStringLiteral("home"));
        const qsizetype ownedActions = mMenu->findChildren<QAction *>(Qt::FindDirectChildrenOnly).size();

        const QList<Entry> repeated{
            makeEntry(QStringLiteral("home")),
            {.id = QStringLiteral("home"), .text = QStringLiteral("duplicate"), .icon = {}},
        };
        mList->sync(repeated, QStringLiteral("home"));
        mList->sync(repeated, QStringLiteral("home"));

        QCOMPARE(mMenu->actions(), QList<QAction *>{home});
        QCOMPARE(mList->action(QStringLiteral("home")), home);
        QCOMPARE(home->text(), QStringLiteral("home"));
        QCOMPARE(mMenu->findChildren<QAction *>(Qt::FindDirectChildrenOnly).size(), ownedActions);
    }

    void emptyShowsDisabledPlaceholder()
    {
        mList->sync(twoEntries, QStringLiteral("home"));
        mList->sync({}, QString{});

        QCOMPARE(mMenu->actions().size(), 1);
        QCOMPARE(mMenu->actions().constFirst()->text(), QStringLiteral("No accounts"));
        QVERIFY(!mMenu->actions().constFirst()->isEnabled());

        mList->sync(twoEntries, QStringLiteral("home"));
        QCOMPARE(mMenu->actions().size(), 2);
    }
};

} // namespace

QTEST_MAIN(TestExclusiveActionList)
#include "test_exclusive_action_list.moc"
