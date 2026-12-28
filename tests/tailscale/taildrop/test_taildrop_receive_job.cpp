#include <QSignalSpy>
#include <QTest>

#include "tailscale/taildrop/taildrop_receive_job.hpp"

class TestTaildropReceiveJob : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    static void jobIdsAreUnique()
    {
        QVERIFY(nextTaildropJobId() != nextTaildropJobId());
    }

    static void succeeds()
    {
        TaildropReceiveJob job(QStringLiteral("a.txt"), 10);
        job.setAutoDelete(false);
        QSignalSpy result(&job, &KJob::result);
        job.start();
        QVERIFY(job.filePath().isEmpty());

        job.setBytesReceived(5);
        QCOMPARE(job.progress(), 0.5);
        job.setBytesReceived(99);
        QCOMPARE(job.progress(), 1.0);

        job.succeed(QStringLiteral("/tmp/a (1).txt"));
        QCOMPARE(job.phase(), TaildropReceiveJob::Phase::Done);
        QCOMPARE(job.filePath(), QStringLiteral("/tmp/a (1).txt"));
        QVERIFY(!job.failed());

        // A finished job stays as it is.
        job.failReceive(QStringLiteral("late"));
        job.abort();
        QVERIFY(!job.failed());
        QCOMPARE(result.count(), 1);
    }

    static void fails()
    {
        TaildropReceiveJob job(QStringLiteral("a.txt"), 10);
        QSignalSpy result(&job, &KJob::result);
        job.start();
        job.failReceive(QStringLiteral("disk full"));
        QVERIFY(job.failed());
        QCOMPARE(job.errorMessage(), QStringLiteral("disk full"));
        QVERIFY(!job.isAutoDelete()); // stays until dismissed
        QCOMPARE(result.count(), 1);
    }

    static void aborts()
    {
        TaildropReceiveJob job(QStringLiteral("a.txt"), 0);
        job.setAutoDelete(false);
        QSignalSpy result(&job, &KJob::result);
        job.start();
        job.abort();
        QCOMPARE(job.error(), int(KJob::KilledJobError));
        QVERIFY(!job.failed());
        QCOMPARE(result.count(), 1);
    }
};

QTEST_GUILESS_MAIN(TestTaildropReceiveJob)
#include "test_taildrop_receive_job.moc"
