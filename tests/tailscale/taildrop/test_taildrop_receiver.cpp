// Plain string literals keep the test readable.
#undef QT_NO_CAST_FROM_ASCII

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
#include <set>

#include "ktailctl_config.h"
#include "tailscale/taildrop/taildrop_receive_files.hpp"
#include "tailscale/taildrop/taildrop_receiver.hpp"

using Strategy = Config::EnumTaildropReceiveConflictStrategy;
using namespace std::chrono_literals;

// --- The stub of the Go wrapper ------------------------------------------------------------------------------------------------------------------------------

namespace
{
struct Fake {
    std::mutex mutex;
    std::condition_variable changed;
    QMap<QString, QByteArray> inbox;
    QString listKind, fetchKind, deleteKind; // non-empty makes the call fail
    bool blockFetch = false;
    bool fetching = false;
    int fetches = 0;
    std::set<quint64> cancelled;

    void reset()
    {
        const std::scoped_lock lock(mutex);
        inbox.clear();
        listKind.clear();
        fetchKind.clear();
        deleteKind.clear();
        blockFetch = fetching = false;
        fetches = 0;
    }
    template<typename F>
    auto locked(F change)
    {
        const std::scoped_lock lock(mutex);
        changed.notify_all();
        return change();
    }
} fake;

auto reply(const QString &kind, const QJsonArray &files = {}) -> char *
{
    const QJsonObject object{{"files", files}, {"error", kind.isEmpty() ? QString() : "failed: " + kind}, {"kind", kind}};
    return strdup(QJsonDocument(object).toJson().constData());
}

auto text(const GoString *string) -> QString
{
    return QString::fromUtf8(string->p, static_cast<qsizetype>(string->n));
}
} // namespace

extern "C" {
char *tailscaleTaildropWaitingFiles(GoUint64 jobID, GoInt64 waitSeconds)
{
    std::unique_lock lock(fake.mutex);
    if (waitSeconds > 0) {
        fake.changed.wait(lock, [&] {
            return fake.cancelled.contains(jobID) || !fake.inbox.isEmpty() || !fake.listKind.isEmpty();
        });
    }
    if (fake.cancelled.contains(jobID)) {
        return reply("cancelled");
    }
    if (!fake.listKind.isEmpty()) {
        return reply(fake.listKind);
    }
    QJsonArray files;
    for (auto it = fake.inbox.cbegin(); it != fake.inbox.cend(); ++it) {
        files.append(QJsonObject{{"name", it.key()}, {"size", it.value().size()}});
    }
    return reply({}, files);
}

char *tailscaleTaildropFetch(GoUint64 jobID, GoString *name, GoString *destPath, tailscale_taildrop_progress_callback callback, void *userdata)
{
    std::unique_lock lock(fake.mutex);
    ++fake.fetches;
    fake.fetching = true;
    fake.changed.wait(lock, [&] {
        return !fake.blockFetch || fake.cancelled.contains(jobID);
    });
    if (fake.cancelled.contains(jobID)) {
        return reply("cancelled");
    }
    if (!fake.fetchKind.isEmpty()) {
        return reply(fake.fetchKind);
    }
    const QByteArray content = fake.inbox.value(text(name));
    QFile file(text(destPath));
    if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size()) {
        return reply("other");
    }
    callback(userdata, content.size());
    return reply({});
}

char *tailscaleTaildropDeleteFile(GoString *name)
{
    const std::scoped_lock lock(fake.mutex);
    if (!fake.deleteKind.isEmpty()) {
        return reply(fake.deleteKind);
    }
    fake.inbox.remove(text(name));
    return reply({});
}

void tailscaleTaildropCancel(GoUint64 jobID)
{
    fake.locked([&] {
        fake.cancelled.insert(jobID);
    });
}

void tailscaleTaildropRelease(GoUint64 /*jobID*/)
{
}
}

// --- Tests ---------------------------------------------------------------------------------------------------------------------------------------------------

class TestTaildropReceiver : public QObject
{
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> mDir;
    std::unique_ptr<TaildropReceiver> mReceiver;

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
        return QDir(mDir->path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);
    }
    void deliver(const QString &name, const QByteArray &data)
    {
        fake.locked([&] {
            fake.inbox.insert(name, data);
        });
    }
    auto inboxSize() const -> int
    {
        return fake.locked([] {
            return static_cast<int>(fake.inbox.size());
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
        fake.reset();
        mDir = std::make_unique<QTemporaryDir>();
        Config::self()->setTaildropReceiveDirectory(mDir->path());
        Config::self()->setTaildropReceiveConflictStrategy(Strategy::Rename);
        mReceiver = std::make_unique<TaildropReceiver>(nullptr, 20ms);
    }

    void cleanup()
    {
        mReceiver.reset();
    }

    void names()
    {
        using namespace Taildrop;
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
        QTemporaryDir other("/dev/shm/ktailctl-test-XXXXXX");
        if (!other.isValid()) {
            QSKIP("no /dev/shm");
        }
        QFile part(other.filePath("part"));
        QVERIFY(part.open(QIODevice::WriteOnly));
        part.write("data");
        part.close();
        write("a.txt", "old");
        const auto saved = Taildrop::commitFile(part.fileName(), mDir->path(), "a.txt", Strategy::Rename);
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
        QCOMPARE(mReceiver->state(), TaildropReceiver::State::Waiting);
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
        QCOMPARE(fake.fetches, 0);
        QVERIFY(QFile::remove(path("a.txt")));
        QTRY_COMPARE(content("a.txt"), "new");
        QTRY_COMPARE(jobs(), 0); // the stale failure is gone
    }

    void rejectsInvalidNames()
    {
        deliver("../evil", "x");
        mReceiver->start();
        QTRY_VERIFY(failedJob());
        QCOMPARE(fake.fetches, 0);
        QVERIFY(entries().isEmpty());
        mReceiver->jobModel()->at(0)->dismiss();
        QCOMPARE(jobs(), 0);
    }

    void retriesAFailedFetch()
    {
        fake.fetchKind = "other";
        deliver("a.txt", "x");
        mReceiver->start();
        QTRY_VERIFY(failedJob());
        QVERIFY(entries().isEmpty()); // no part file left behind
        fake.locked([] {
            fake.fetchKind.clear();
        });
        QTRY_COMPARE(content("a.txt"), "x");
        QTRY_COMPARE(jobs(), 0);
    }

    void failedDeleteDoesNotSaveAgain()
    {
        fake.deleteKind = "other";
        deliver("a.txt", "x");
        mReceiver->start();
        QTRY_COMPARE(content("a.txt"), "x");
        QTest::qWait(150);
        QCOMPARE(entries(), QStringList({"a.txt"}));
        QCOMPARE(fake.locked([] {
            return fake.fetches;
        }),
                 1);
        fake.locked([] {
            fake.deleteKind.clear();
        });
        QTRY_COMPARE(inboxSize(), 0);
    }

    void stopDuringAFetchLeavesNothing()
    {
        fake.blockFetch = true;
        deliver("a.txt", "x");
        mReceiver->start();
        QTRY_COMPARE(jobs(), 1);
        QTRY_VERIFY(fake.locked([] {
            return fake.fetching;
        }));
        mReceiver->stop();
        QCOMPARE(jobs(), 0);
        QVERIFY(entries().isEmpty());
        QCOMPARE(inboxSize(), 1);
        QCOMPARE(mReceiver->state(), TaildropReceiver::State::Stopped);
    }

    void stopInterruptsThePause()
    {
        mReceiver = std::make_unique<TaildropReceiver>(nullptr, 1h);
        fake.listKind = "other";
        mReceiver->start();
        QTRY_COMPARE(mReceiver->state(), TaildropReceiver::State::Error);
        QVERIFY(mReceiver->running());
        mReceiver->stop(); // would hang the test if the pause was not interrupted
        QVERIFY(!mReceiver->running());
    }

    void recoversFromInboxErrors()
    {
        fake.listKind = "other";
        mReceiver->start();
        QTRY_COMPARE(mReceiver->state(), TaildropReceiver::State::Error);
        fake.locked([] {
            fake.listKind.clear();
        });
        QTRY_COMPARE(mReceiver->state(), TaildropReceiver::State::Waiting);
    }

    void accessDeniedEndsTheLoopUntilRetried()
    {
        fake.listKind = "accessDenied";
        mReceiver->start();
        QTRY_VERIFY(!mReceiver->running());
        QCOMPARE(mReceiver->state(), TaildropReceiver::State::Error);
        fake.listKind.clear();
        mReceiver->retryIfDenied();
        QTRY_COMPARE(mReceiver->state(), TaildropReceiver::State::Waiting);
    }

    void restartsOnANewDirectory()
    {
        Config::self()->setTaildropReceiveDirectory(path("missing"));
        mReceiver->start();
        QTRY_VERIFY(!mReceiver->running() && mReceiver->state() == TaildropReceiver::State::Error);
        Config::self()->setTaildropReceiveDirectory(mDir->path());
        QTRY_COMPARE(mReceiver->state(), TaildropReceiver::State::Waiting);
    }
};

QTEST_GUILESS_MAIN(TestTaildropReceiver)
#include "test_taildrop_receiver.moc"
