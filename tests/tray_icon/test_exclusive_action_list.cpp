#include <QAction>
#include <QMenu>
#include <QObject>
#include <QStringList>
#include <QTest>

#include "tray_icon/tray_menu_util.hpp"

namespace
{

using Entry = TrayMenuUtil::ExclusiveActionList::Entry;

const QList<Entry> twoEntries{
    {.id = QStringLiteral("home"), .text = QStringLiteral("home"), .icon = {}},
    {.id = QStringLiteral("work"), .text = QStringLiteral("work"), .icon = {}},
};

class TestExclusiveActionList : public QObject
{
    Q_OBJECT

    QMenu *mMenu = nullptr;
    TrayMenuUtil::ExclusiveActionList *mList = nullptr;
    QStringList mActivated;

private Q_SLOTS:
    void init()
    {
        mMenu = new QMenu;
        mActivated.clear();
        mList = new TrayMenuUtil::ExclusiveActionList(mMenu, QStringLiteral("No accounts"), [this](const QString &id) {
            mActivated.append(id);
        });
    }

    void cleanup()
    {
        delete mList;
        delete mMenu;
    }

    // Tray hosts address menu items by DBusMenu ids, which belong to the QAction. Recreating the actions when the current
    // entry changes leaves a menu the host is still showing pointing at ids that no longer exist, so clicks on it are lost.
    void actionsSurviveCurrentChange()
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

    // Clicking the current entry must neither uncheck it (which looks like "disconnected") nor activate anything.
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

    // If activating fails, the next sync puts the check mark back on the entry that is really current.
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
