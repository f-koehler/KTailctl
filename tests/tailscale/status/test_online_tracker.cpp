#include <QTest>

#include "tailscale/status/online_tracker.hpp"

namespace
{

using BackendState = Status::BackendState;
using Change = OnlineTracker::Change;

class TestOnlineTracker : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    static void onlyRunningWithDaemonCountsAsOnline()
    {
        QVERIFY(OnlineTracker::isOnline(BackendState::Running, true));
        QVERIFY(!OnlineTracker::isOnline(BackendState::Running, false));
        QVERIFY(!OnlineTracker::isOnline(BackendState::Starting, true));
        QVERIFY(!OnlineTracker::isOnline(BackendState::Stopped, true));
        QVERIFY(!OnlineTracker::isOnline(BackendState::NeedsLogin, true));
        QVERIFY(!OnlineTracker::isOnline(BackendState::NeedsMachineAuth, true));
        QVERIFY(!OnlineTracker::isOnline(BackendState::NoState, true));
    }

    static void firstObservationIsOnlyABaseline()
    {
        OnlineTracker online;
        QCOMPARE(online.update(BackendState::Running, true), Change::None);

        OnlineTracker offline;
        QCOMPARE(offline.update(BackendState::Stopped, true), Change::None);
    }

    static void reportsEachTransitionOnce()
    {
        OnlineTracker tracker;
        QCOMPARE(tracker.update(BackendState::Stopped, true), Change::None);
        QCOMPARE(tracker.update(BackendState::Stopped, true), Change::None);
        QCOMPARE(tracker.update(BackendState::Running, true), Change::WentOnline);
        QCOMPARE(tracker.update(BackendState::Running, true), Change::None);
        QCOMPARE(tracker.update(BackendState::Stopped, true), Change::WentOffline);
        QCOMPARE(tracker.update(BackendState::Stopped, true), Change::None);
    }

    static void startingIsNotReportedAsOnline()
    {
        OnlineTracker tracker;
        QCOMPARE(tracker.update(BackendState::Stopped, true), Change::None);
        QCOMPARE(tracker.update(BackendState::Starting, true), Change::None);
        QCOMPARE(tracker.update(BackendState::Running, true), Change::WentOnline);
    }

    static void losingTheLoginIsOffline()
    {
        OnlineTracker tracker;
        QCOMPARE(tracker.update(BackendState::Running, true), Change::None);
        QCOMPARE(tracker.update(BackendState::NeedsLogin, true), Change::WentOffline);
    }

    static void daemonStopAndRestartWhileStateStaysRunning()
    {
        // The backend state is not refreshed while the daemon is down, so it still reads Running when the daemon comes back.
        OnlineTracker tracker;
        QCOMPARE(tracker.update(BackendState::Running, true), Change::None);
        QCOMPARE(tracker.update(BackendState::Running, false), Change::WentOffline);
        QCOMPARE(tracker.update(BackendState::Running, false), Change::None);
        QCOMPARE(tracker.update(BackendState::Running, true), Change::WentOnline);
    }

    static void statusNotReadYetDoesNotSetTheBaseline()
    {
        // A running daemon without a state means the first status has not been read yet, that is not a real observation.
        OnlineTracker tracker;
        QCOMPARE(tracker.update(BackendState::NoState, true), Change::None);
        QCOMPARE(tracker.update(BackendState::Running, true), Change::None); // first real observation: baseline only
        QCOMPARE(tracker.update(BackendState::Stopped, true), Change::WentOffline);
    }

    static void daemonDownAtStartupIsAnOfflineBaseline()
    {
        OnlineTracker tracker;
        QCOMPARE(tracker.update(BackendState::NoState, false), Change::None);
        QCOMPARE(tracker.update(BackendState::Running, true), Change::WentOnline);
    }
};

}

QTEST_GUILESS_MAIN(TestOnlineTracker)
#include "test_online_tracker.moc"
