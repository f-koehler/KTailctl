#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <libktailctl_wrapper.h>
#include <mutex>
#include <qdatetime.h>
#include <qdir.h>
#include <qfiledevice.h>
#include <qtestcase.h>
#include <qtestsupport_core.h>
#include <set>

#include "ktailctl_config.h"
#include "tailscale/taildrop/receive_files.hpp"
#include "tailscale/taildrop/receiver.hpp"

using namespace Taildrop;

using Strategy = Config::EnumTaildropReceiveConflictStrategy;
using namespace std::chrono_literals;

// --- The stub of the Go wrapper ------------------------------------------------------------------------------------------------------------------------------

// The test binary does not link the Go library. Instead it defines the extern "C" functions below, so Receiver talks to Fake: an in-memory stand-in for
// the inbox of tailscaled. The tests fill the inbox with deliver() and make calls fail by setting one of the *Kind members to an error kind of the Go API
// ("other", "accessDenied"); an empty *Kind means the call succeeds.
//
// The receiver calls the wrapper from its own thread, while the test thread changes the Fake, so everything is guarded by mutex. Use locked() to access the
// Fake while the receiver may be running; plain access is only safe before start() and after stop().
namespace
{
struct Fake {
    std::mutex mutex;
    // Notified whenever locked() changes something, to wake up a call that waits for a file, for a fetch to be unblocked or for its job to be cancelled.
    std::condition_variable changed;
    // The inbox of tailscaled: file name to content.
    QMap<QString, QByteArray> inbox;
    // When not empty, the call fails with this kind (and an error message built from it)
    QString listKind; // tailscaleTaildropWaitingFiles
    QString fetchKind; // tailscaleTaildropFetch
    QString deleteKind; // tailscaleTaildropDeleteFile
    // The active login profile, and one to switch to when a fetch completes.
    QString profile = "first";
    QString switchOnFetch;
    // When not empty, the next delete happens but reports a failure, and a file of the same name with this content arrives.
    QByteArray arrivesOnLostDelete;
    // Makes tailscaleTaildropFetch hang until its job is cancelled, to test stopping during a transfer.
    bool blockFetch = false;
    // Makes tailscaleTaildropDeleteFile hang regardless of cancelling, like a worker stuck in the filesystem.
    bool blockDelete = false;
    // Set once a fetch has started and never reset, so a test can wait for the receiver to be in the middle of one.
    bool fetching = false;
    // Number of started fetches, to check that a file was (not) fetched again.
    int fetches = 0;
    // Jobs cancelled by tailscaleTaildropCancel. Never cleared, because every job ID is only used once.
    std::set<quint64> cancelled;

    void reset()
    {
        const std::scoped_lock lock(mutex);
        inbox.clear();
        listKind.clear();
        fetchKind.clear();
        deleteKind.clear();
        arrivesOnLostDelete.clear();
        profile = "first";
        switchOnFetch.clear();
        blockFetch = false;
        blockDelete = false;
        fetching = false;
        fetches = 0;
    }
    // Runs change while holding the mutex and wakes up the waiting calls so they see its effect.
    template<typename F>
    auto locked(F change)
    {
        const std::scoped_lock lock(mutex);
        changed.notify_all();
        return change();
    }
};

auto fake() -> Fake &
{
    static Fake instance;
    return instance;
}

// Builds the JSON reply the Go wrapper would return, see taildrop_receive.go. The caller owns the string, like with the real one.
auto reply(const QString &kind, const QJsonArray &files = {}, const QString &profile = {}) -> char *
{
    const QJsonObject object{{"files", files}, {"profile", profile}, {"error", kind.isEmpty() ? QString() : "failed: " + kind}, {"kind", kind}};
    return strdup(QJsonDocument(object).toJson().constData());
}

auto text(const GoString *string) -> QString
{
    return QString::fromUtf8(string->p, static_cast<qsizetype>(string->n));
}
} // namespace

extern "C" {
// Like the real one: lists the inbox, but if it is empty and waitSeconds is positive, waits for a file. Unlike the real one, it never times out and waits for
// a delivery, a failure to inject or the cancelling of the job, so tests must not rely on the receiver polling.
char *tailscaleTaildropWaitingFiles(GoUint64 jobID, GoInt64 waitSeconds)
{
    std::unique_lock lock(fake().mutex);
    if (waitSeconds > 0) {
        fake().changed.wait(lock, [jobID] {
            return fake().cancelled.contains(jobID) || !fake().inbox.isEmpty() || !fake().listKind.isEmpty();
        });
    }
    if (fake().cancelled.contains(jobID)) {
        return reply("cancelled");
    }
    if (!fake().listKind.isEmpty()) {
        return reply(fake().listKind);
    }
    QJsonArray files;
    for (auto it = fake().inbox.cbegin(); it != fake().inbox.cend(); ++it) {
        files.append(QJsonObject{{"name", it.key()}, {"size", it.value().size()}});
    }
    return reply({}, files, fake().profile);
}

// Writes the content of the file to dest and reports its size as progress. The file stays in the inbox, like with the real one.
char *tailscaleTaildropFetch(GoUint64 jobID, GoString *name, int dest, tailscale_taildrop_progress_callback callback, void *userdata)
{
    std::unique_lock lock(fake().mutex);
    ++fake().fetches;
    fake().fetching = true;
    fake().changed.wait(lock, [jobID] {
        return !fake().blockFetch || fake().cancelled.contains(jobID);
    });
    if (fake().cancelled.contains(jobID)) {
        return reply("cancelled");
    }
    if (!fake().fetchKind.isEmpty()) {
        return reply(fake().fetchKind);
    }
    const QByteArray content = fake().inbox.value(text(name));
    QFile file;
    if (!file.open(dest, QIODevice::WriteOnly) || file.write(content) != content.size()) {
        return reply("other");
    }
    callback(userdata, content.size());
    if (!fake().switchOnFetch.isEmpty()) {
        fake().profile = std::exchange(fake().switchOnFetch, {});
    }
    return reply({});
}

char *tailscaleTaildropDeleteFile(GoString *name, GoString *profile)
{
    std::unique_lock lock(fake().mutex);
    fake().changed.wait(lock, [] {
        return !fake().blockDelete;
    });
    if (text(profile) != fake().profile) {
        return reply("other");
    }
    if (!fake().deleteKind.isEmpty()) {
        return reply(fake().deleteKind);
    }
    if (!fake().arrivesOnLostDelete.isEmpty()) {
        fake().inbox.insert(text(name), std::exchange(fake().arrivesOnLostDelete, {}));
        return reply("other");
    }
    fake().inbox.remove(text(name));
    return reply({});
}

void tailscaleTaildropCancel(GoUint64 jobID)
{
    fake().locked([jobID] {
        fake().cancelled.insert(jobID);
    });
}

void tailscaleTaildropRelease(GoUint64 /*jobID*/)
{
    // The fake keeps nothing per job that would have to be freed.
}
}

// --- Tests ---------------------------------------------------------------------------------------------------------------------------------------------------

class TestTaildropReceiver : public QObject // NOSONAR: a test class may have many methods
{
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> mDir;
    std::unique_ptr<Receiver> mReceiver;

    auto path(const QString &name) const -> QString
    {
        return mDir->filePath(name);
    }
    auto content(const QString &name) const -> QByteArray
    {
        QFile file(path(name));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("<missing>");
    }
    void write(const QString &name, const QByteArray &data) const
    {
        QFile file(path(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(data);
    }
    auto entries() const -> QStringList
    {
        constexpr auto filter = QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot;
        QStringList result = QDir(mDir->path()).entryList(filter);
        // The staging directory stays, only what is left in it counts.
        if (result.removeOne(".ktailctl-receive")) {
            for (const QString &name : QDir(path(".ktailctl-receive")).entryList(filter)) {
                result.append(".ktailctl-receive/" + name);
            }
        }
        return result;
    }
    void deliver(const QString &name, const QByteArray &data)
    {
        fake().locked([&name, &data] {
            fake().inbox.insert(name, data);
        });
    }
    auto inboxSize() const -> int
    {
        return fake().locked([] {
            return static_cast<int>(fake().inbox.size());
        });
    }
    auto jobs() const -> int
    {
        return mReceiver->jobModel()->rowCount({});
    }
    auto failedJob() const -> bool
    {
        return jobs() == 1 && mReceiver->jobModel()->at(0)->failed();
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        Config::self()->setNotificationTaildropReceiveCompleted(false);
        Config::self()->setNotificationTaildropReceiveFailed(false);
    }

    void init()
    {
        fake().reset();
        mDir = std::make_unique<QTemporaryDir>();
        Config::self()->setTaildropReceiveDirectory(QUrl::fromLocalFile(mDir->path()));
        Config::self()->setTaildropReceiveConflictStrategy(Strategy::Rename);
        mReceiver = std::make_unique<Receiver>(nullptr, 20ms);
    }

    void cleanup()
    {
        mReceiver.reset();
    }

    void names()
    {
        for (const auto &bad : {QString(), QString("."), QString(".."), QString("a/b"), QString("a\\b"), QString(QChar(u'\0'))}) {
            QVERIFY(!isSafeFileName(bad));
        }
        QVERIFY(isSafeFileName("..a"));
        QCOMPARE(numberedName("a.tar.gz", 1), "a.tar (1).gz");
        QCOMPARE(numberedName(".bashrc", 2), ".bashrc (2)");
        QCOMPARE(numberedName("plain", 3), "plain (3)");
    }

    // Linking across filesystems fails like linking on a filesystem without hard links.
    void copiesWhereItCannotLink()
    {
        QTemporaryDir other("/dev/shm/ktailctl-test-XXXXXX"); // NOSONAR: QTemporaryDir creates a private directory
        if (!other.isValid()) {
            QSKIP("no /dev/shm");
        }
        QFile part(other.filePath("part"));
        QVERIFY(part.open(QIODevice::WriteOnly));
        part.write("data");
        part.close();
        write("a.txt", "old");
        const auto saved = commitFile(part.fileName(), mDir->path(), "a.txt", Strategy::Rename);
        QVERIFY(saved.has_value());
        QCOMPARE(*saved, path("a (1).txt"));
        QCOMPARE(content("a (1).txt"), "data");
        QCOMPARE(content("a.txt"), "old");
    }

    void receivesBacklogAndLaterFiles()
    {
        deliver("a.txt", "one");
        mReceiver->start();
        QTRY_COMPARE(content("a.txt"), "one");
        QTRY_COMPARE(inboxSize(), 0);
        deliver("b.txt", "two");
        QTRY_COMPARE(content("b.txt"), "two");
        QTRY_COMPARE(jobs(), 0);
        QCOMPARE(entries(), QStringList({"a.txt", "b.txt"}));
        QCOMPARE(mReceiver->state(), Receiver::State::Waiting);
    }

    void renames()
    {
        write("a.txt", "old");
        deliver("a.txt", "new");
        mReceiver->start();
        QTRY_COMPARE(content("a (1).txt"), "new");
        QCOMPARE(content("a.txt"), "old");
    }

    void overwritesTheLinkNotItsTarget()
    {
        write("victim", "keep");
        QVERIFY(QFile::link(path("victim"), path("a.txt")));
        Config::self()->setTaildropReceiveConflictStrategy(Strategy::Overwrite);
        deliver("a.txt", "new");
        mReceiver->start();
        QTRY_COMPARE(inboxSize(), 0);
        QCOMPARE(content("a.txt"), "new");
        QCOMPARE(content("victim"), "keep");
        QVERIFY(!QFileInfo(path("a.txt")).isSymLink());
    }

    void skipWaitsForTheConflictToBeResolved()
    {
        write("a.txt", "old");
        Config::self()->setTaildropReceiveConflictStrategy(Strategy::Skip);
        deliver("a.txt", "new");
        mReceiver->start();
        QTRY_VERIFY(failedJob());
        QTest::qWait(100);
        QCOMPARE(jobs(), 1); // retries are silent
        QCOMPARE(fake().fetches, 0);
        QVERIFY(QFile::remove(path("a.txt")));
        QTRY_COMPARE(content("a.txt"), "new");
        QTRY_COMPARE(jobs(), 0); // the stale failure is gone
    }

    void rejectsInvalidNames()
    {
        deliver("../evil", "x");
        mReceiver->start();
        QTRY_VERIFY(failedJob());
        QCOMPARE(fake().fetches, 0);
        QVERIFY(entries().isEmpty());
        mReceiver->jobModel()->at(0)->dismiss();
        QCOMPARE(jobs(), 0);
    }

    void retriesAFailedFetch()
    {
        fake().fetchKind = "other";
        deliver("a.txt", "x");
        mReceiver->start();
        QTRY_VERIFY(failedJob());
        QVERIFY(entries().isEmpty()); // no part file left behind
        fake().locked([] {
            fake().fetchKind.clear();
        });
        QTRY_COMPARE(content("a.txt"), "x");
        QTRY_COMPARE(jobs(), 0);
    }

    void failedDeleteDoesNotSaveAgain()
    {
        fake().deleteKind = "other";
        deliver("a.txt", "x");
        mReceiver->start();
        QTRY_COMPARE(content("a.txt"), "x");
        QTest::qWait(150);
        QCOMPARE(entries(), QStringList({"a.txt"}));
        fake().locked([] {
            fake().deleteKind.clear();
        });
        QTRY_COMPARE(inboxSize(), 0);
    }

    void unconfirmedDeleteDoesNotDiscardANewFile()
    {
        fake().arrivesOnLostDelete = "two";
        deliver("a.txt", "one");
        mReceiver->start();
        QTRY_COMPARE(content("a (1).txt"), "two");
        QCOMPARE(content("a.txt"), "one");
        QTRY_COMPARE(inboxSize(), 0);
    }

    void profileSwitchDoesNotDeleteFromTheNewInbox()
    {
        mReceiver = std::make_unique<Receiver>(nullptr, 1h); // no second round
        fake().switchOnFetch = "second";
        deliver("a.txt", "x");
        mReceiver->start();
        QTRY_COMPARE(content("a.txt"), "x");
        QTest::qWait(50);
        QCOMPARE(inboxSize(), 1);
    }

    void stopDuringAFetchLeavesNothing()
    {
        fake().blockFetch = true;
        deliver("a.txt", "x");
        mReceiver->start();
        QTRY_COMPARE(jobs(), 1);
        QTRY_VERIFY(fake().locked([] {
            return fake().fetching;
        }));
        mReceiver->stop();
        QCOMPARE(jobs(), 0);
        QTRY_VERIFY(entries().isEmpty());
        QCOMPARE(inboxSize(), 1);
        QCOMPARE(mReceiver->state(), Receiver::State::Stopped);
    }

    void stopDoesNotWaitForABlockedWorker()
    {
        fake().blockDelete = true;
        deliver("a.txt", "x");
        mReceiver->start();
        QTRY_COMPARE(content("a.txt"), "x");
        mReceiver->stop(); // would hang the test if it joined the worker
        QVERIFY(!mReceiver->running());
        mReceiver->start();
        QTest::qWait(100);
        QCOMPARE(mReceiver->state(), Receiver::State::Starting); // the runs do not overlap
        fake().locked([] {
            fake().blockDelete = false;
        });
        QTRY_COMPARE(mReceiver->state(), Receiver::State::Waiting);
        QCOMPARE(inboxSize(), 0);
    }

    void stopInterruptsThePause()
    {
        mReceiver = std::make_unique<Receiver>(nullptr, 1h);
        fake().listKind = "other";
        mReceiver->start();
        QTRY_COMPARE(mReceiver->state(), Receiver::State::Error);
        QVERIFY(mReceiver->running());
        mReceiver->stop(); // would hang the test if the pause was not interrupted
        QVERIFY(!mReceiver->running());
    }

    void recoversFromInboxErrors()
    {
        fake().listKind = "other";
        mReceiver->start();
        QTRY_COMPARE(mReceiver->state(), Receiver::State::Error);
        fake().locked([] {
            fake().listKind.clear();
        });
        QTRY_COMPARE(mReceiver->state(), Receiver::State::Waiting);
    }

    void accessDeniedEndsTheLoopUntilRetried()
    {
        fake().listKind = "accessDenied";
        mReceiver->start();
        QTRY_VERIFY(!mReceiver->running());
        QCOMPARE(mReceiver->state(), Receiver::State::Error);
        fake().listKind.clear();
        mReceiver->retryIfDenied();
        QTRY_COMPARE(mReceiver->state(), Receiver::State::Waiting);
    }

    void restartsOnANewDirectory()
    {
        Config::self()->setTaildropReceiveDirectory(QUrl::fromLocalFile(path("missing")));
        mReceiver->start();
        QTRY_VERIFY(!mReceiver->running() && mReceiver->state() == Receiver::State::Error);
        Config::self()->setTaildropReceiveDirectory(QUrl::fromLocalFile(mDir->path()));
        QTRY_COMPARE(mReceiver->state(), Receiver::State::Waiting);
    }

    void restartKeepsFailedRow()
    {
        write("a.txt", "old");
        Config::self()->setTaildropReceiveConflictStrategy(Strategy::Skip);
        deliver("a.txt", "new");
        mReceiver->start();
        QTRY_VERIFY(failedJob());
        mReceiver->stop();
        mReceiver->start();
        QTest::qWait(100);
        QCOMPARE(jobs(), 1);
    }

    void removesOldPartFile()
    {
        QVERIFY(QDir(mDir->path()).mkdir(".ktailctl-receive"));
        const auto old_file = QStringLiteral(".ktailctl-receive/.ktailctl-receive-0.part");
        const auto new_file = QStringLiteral(".ktailctl-receive/.ktailctl-receive-1.part");
        const auto writeAt = [this](const QString &name, int offsetSecs) {
            QFile file(path(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("test");
            file.flush();
            QVERIFY(file.setFileTime(QDateTime::currentDateTime().addSecs(offsetSecs), QFileDevice::FileModificationTime));
        };
        writeAt(old_file, -10);
        writeAt(new_file, 10);
        mReceiver->start();
        QTRY_COMPARE(mReceiver->state(), Receiver::State::Waiting);
        QCOMPARE(entries(), QStringList({new_file}));
    }

    void cleanupLeavesDownloadsAlone()
    {
        const auto name = QStringLiteral(".ktailctl-receive-report.part");
        write(name, "keep");
        QFile file(path(name));
        QVERIFY(file.open(QIODevice::ReadWrite));
        QVERIFY(file.setFileTime(QDateTime::currentDateTime().addSecs(-10), QFileDevice::FileModificationTime));
        mReceiver->start();
        QTRY_COMPARE(mReceiver->state(), Receiver::State::Waiting);
        QCOMPARE(content(name), "keep");
    }

    void refusesALinkAsStagingDirectory()
    {
        QTemporaryDir other;
        QVERIFY(QFile::link(other.path(), path(".ktailctl-receive")));
        mReceiver->start();
        QTRY_VERIFY(!mReceiver->running() && mReceiver->state() == Receiver::State::Error);
        QVERIFY(QDir(other.path()).isEmpty());
    }

    void retriesAreShown()
    {
        fake().fetchKind = "other";
        deliver("a.txt", "x");
        mReceiver->start();
        QTRY_VERIFY(failedJob());
        fake().locked([] {
            fake().fetchKind.clear();
            fake().blockFetch = true;
        });
        QTRY_COMPARE(mReceiver->state(), Receiver::State::Receiving);
        QVERIFY(!failedJob());
        QCOMPARE(jobs(), 1);
    }
};

QTEST_GUILESS_MAIN(TestTaildropReceiver)
#include "test_taildrop_receiver.moc"
