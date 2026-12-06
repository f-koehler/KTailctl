#include "pinger.hpp"

#include <QByteArray>
#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QMetaObject>
#include <QMetaType>
#include <QPointer>
#include <QStringLiteral>
#include <QTimer>
#include <algorithm>
#include <cstdlib>
#include <libktailctl_wrapper.h>
#include <memory>
#include <numeric>
#include <threadweaver/lambda.h>
#include <threadweaver/queue.h>
#include <threadweaver/queueing.h>
#include <utility>

#include "tailscale/go_buffer.hpp"

namespace
{
// Runs on a ThreadWeaver worker thread: performs exactly one blocking ping via
// the Go wrapper and parses its JSON result into a PingSample.
auto performPing(const QString &address, double timeoutSeconds) -> PingSample
{
    PingSample sample;
    sample.time = QDateTime::currentDateTimeUtc();

    const QByteArray addrUtf8 = address.toUtf8();
    GoString goAddr;
    goAddr.p = addrUtf8.constData();
    goAddr.n = static_cast<GoInt>(addrUtf8.size());

    const std::unique_ptr<char, decltype(&free)> json_str(tailscalePing(&goAddr, timeoutSeconds), &free);
    if (!json_str) {
        sample.error = QStringLiteral("ping failed");
        return sample;
    }

    const QByteArray buffer = goCStringToByteArray(json_str.get());
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(buffer, &error);
    if (error.error != QJsonParseError::NoError) {
        sample.error = error.errorString();
        return sample;
    }

    const QJsonObject obj = doc.object();
    sample.success = obj.value(QStringLiteral("success")).toBool();
    sample.latencyMs = obj.value(QStringLiteral("latencyMs")).toDouble();
    sample.via = obj.value(QStringLiteral("via")).toString();
    sample.nodeName = obj.value(QStringLiteral("nodeName")).toString();
    sample.error = obj.value(QStringLiteral("error")).toString();
    return sample;
}
}

Pinger::Pinger(QString address, QObject *parent)
    : QObject(parent)
    , mAddress(std::move(address))
    , mTimer(new QTimer(this))
{
    mTimer->setSingleShot(true);
    connect(mTimer, &QTimer::timeout, this, &Pinger::pingNow);
}

void Pinger::start()
{
    if (mRunning) {
        return;
    }
    mRunning = true;
    Q_EMIT runningChanged();
    pingNow(); // ping immediately, then keep going on the timer
}

void Pinger::stop()
{
    if (!mRunning) {
        return;
    }
    mRunning = false;
    mTimer->stop();
    Q_EMIT runningChanged();
    // An already in-flight ping may still deliver one final sample; that is
    // harmless because onSampleReady() only reschedules while mRunning is true.
}

void Pinger::toggle()
{
    if (mRunning) {
        stop();
    } else {
        start();
    }
}

void Pinger::clearHistory()
{
    mHistory.clear();
    mHistoryTimes.clear();
    mMaxLatencyMs = 0.0;
    mHasResult = false;
    Q_EMIT historyChanged();
    Q_EMIT lastResultChanged();
}

void Pinger::pingNow()
{
    if (mInFlight) {
        return;
    }
    mInFlight = true;

    const QString target = mAddress;
    const double timeout = mTimeoutSeconds;
    const QPointer<Pinger> self(this);

    // Run the blocking ping on a ThreadWeaver worker, then hop back to the main
    // thread (guarded by a QPointer) to deliver the result safely.
    ThreadWeaver::Queue::instance()->enqueue(ThreadWeaver::make_job([target, timeout, self]() -> void {
        const PingSample sample = performPing(target, timeout);
        QMetaObject::invokeMethod(qApp, [self, sample]() -> void {
            if (self) {
                self->onSampleReady(sample);
            }
        });
    }));
}

void Pinger::onSampleReady(const PingSample &sample)
{
    mInFlight = false;
    mLast = sample;
    mHasResult = true;
    Q_EMIT lastResultChanged();

    mHistory.append(sample.success ? sample.latencyMs : -1.0);
    mHistoryTimes.append(static_cast<double>(sample.time.toMSecsSinceEpoch()));
    while (mHistory.size() > MaxHistory) {
        mHistory.removeFirst();
        mHistoryTimes.removeFirst();
    }

    mMaxLatencyMs = std::accumulate(mHistory.cbegin(), mHistory.cend(), 0.0, [](double maxLatency, const QVariant &value) -> double {
        return std::max(maxLatency, value.toDouble());
    });
    Q_EMIT historyChanged();

    if (mRunning) {
        mTimer->start(mIntervalMs);
    }
}
