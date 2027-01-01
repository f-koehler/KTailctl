#include <QJsonArray>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTest>
#include <utility>

#include "property_list_model.hpp"
#include "tailscale/status/peer_status.hpp"

namespace
{

using TaildropTarget = PeerStatus::TaildropTargetStatus;

// The Go daemon reports the TaildropTarget as a number.
auto taildropTargetJson(int code) -> QJsonObject
{
    return QJsonObject{{QStringLiteral("TaildropTarget"), code}};
}

// The code of a status as sent by the daemon. It is widened to int, so that codes outside of the enum's range can be represented as well.
constexpr auto taildropTargetCode(TaildropTarget status) -> int
{
    return std::to_underlying(status);
}

auto taildropTargetJson(TaildropTarget status) -> QJsonObject
{
    return taildropTargetJson(taildropTargetCode(status));
}

class TestPeerStatus : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    // NOLINTNEXTLINE(readability-function-cognitive-complexity)
    static void parseBasicFields()
    {
        static constexpr qint64 user_id = 99;
        QJsonObject json{
            {QStringLiteral("ID"), QStringLiteral("n:abc123")},
            {QStringLiteral("PublicKey"), QStringLiteral("nodekey:aabbcc")},
            {QStringLiteral("HostName"), QStringLiteral("my-desktop")},
            {QStringLiteral("DNSName"), QStringLiteral("my-desktop.example.ts.net.")},
            {QStringLiteral("OS"), QStringLiteral("linux")},
            {QStringLiteral("UserId"), user_id},
            {QStringLiteral("AltSharerUserId"), user_id},
            {QStringLiteral("Relay"), QStringLiteral("fra")},
            {QStringLiteral("Online"), true},
            {QStringLiteral("ExitNode"), false},
            {QStringLiteral("ExitNodeOption"), true},
            {QStringLiteral("Active"), true},
        };

        PeerStatus peer;
        peer.updateFromJson(json);

        QCOMPARE(peer.id(), QStringLiteral("n:abc123"));
        QCOMPARE(peer.publicKey(), QStringLiteral("nodekey:aabbcc"));
        QCOMPARE(peer.hostName(), QStringLiteral("my-desktop"));
        QCOMPARE(peer.dnsName(), QStringLiteral("my-desktop.example.ts.net."));
        QCOMPARE(peer.os(), QStringLiteral("linux"));
        QCOMPARE(peer.userId(), user_id);
        QCOMPARE(peer.relay(), QStringLiteral("fra"));
        QCOMPARE(peer.online(), true);
        QCOMPARE(peer.exitNode(), false);
        QCOMPARE(peer.exitNodeOption(), true);
        QCOMPARE(peer.active(), true);
    }

    static void parseIpAndRouteLists()
    {
        QJsonObject json{
            {QStringLiteral("TailscaleIPs"), QJsonArray{QStringLiteral("100.64.0.5"), QStringLiteral("fd7a::5")}},
            {QStringLiteral("AllowedIPs"), QJsonArray{QStringLiteral("100.64.0.5/32")}},
            {QStringLiteral("PrimaryRoutes"), QJsonArray{QStringLiteral("10.0.0.0/8")}},
            {QStringLiteral("Addresses"), QJsonArray{QStringLiteral("100.64.0.5/32")}},
        };

        PeerStatus peer;
        peer.updateFromJson(json);

        QCOMPARE(peer.tailscaleIps().size(), 2);
        QCOMPARE(peer.tailscaleIps().at(0), QStringLiteral("100.64.0.5"));
        QCOMPARE(peer.allowedIps().size(), 1);
        QCOMPARE(peer.primaryRoutes().size(), 1);
        QCOMPARE(peer.primaryRoutes().at(0), QStringLiteral("10.0.0.0/8"));
    }

    static void parseByteCounts()
    {
        static constexpr qint64 received_bytes = 1024L * 1024L;
        static constexpr qint64 transmitted_bytes = 2048L * 1024L;

        QJsonObject json{
            {QStringLiteral("RxBytes"), received_bytes},
            {QStringLiteral("TxBytes"), transmitted_bytes},
        };

        PeerStatus peer;
        peer.updateFromJson(json);

        QCOMPARE(peer.receivedBytes(), received_bytes);
        QCOMPARE(peer.transmittedBytes(), transmitted_bytes);
    }

    static void trafficRates()
    {
        PeerStatus peer;
        const QSignalSpy spy(&peer, &PeerStatus::ratesChanged);

        peer.addTrafficReading(1000, 500, 10'000); // baseline
        peer.addTrafficReading(9000, 900, 10'200); // too close, ignored
        QCOMPARE(spy.count(), 0);

        peer.addTrafficReading(5000, 1500, 12'000);
        QCOMPARE(peer.receiveRates(), (QVariantList{2000.0}));
        QCOMPARE(peer.transmitRates(), (QVariantList{500.0}));
        QCOMPARE(peer.rateTimes(), (QVariantList{12'000.0}));

        peer.addTrafficReading(0, 2500, 13'000); // receive counter reset
        QCOMPARE(peer.receiveRates().constLast().toDouble(), -1.0);
        QCOMPARE(peer.transmitRates().constLast().toDouble(), 1000.0);

        peer.addTrafficReading(100, 2600, 5'000); // clock set back: new baseline
        QCOMPARE(peer.rateTimes().size(), 2);
        peer.addTrafficReading(200, 2700, 6'000);
        QCOMPARE(peer.receiveRates().constLast().toDouble(), 100.0);

        for (int i = 0; i < PeerStatus::MaxRateHistory; ++i) {
            peer.addTrafficReading(200, 2700, 7'000 + (i * 1000));
        }
        QCOMPARE(peer.receiveRates().size(), PeerStatus::MaxRateHistory);
        QCOMPARE(peer.transmitRates().size(), PeerStatus::MaxRateHistory);
        QCOMPARE(peer.rateTimes().size(), PeerStatus::MaxRateHistory);
    }

    static void parseDateFields()
    {
        QJsonObject json{
            {QStringLiteral("Created"), QStringLiteral("2024-01-15T10:30:00.000Z")},
            {QStringLiteral("LastWrite"), QStringLiteral("2025-03-01T12:00:00.000Z")},
            {QStringLiteral("LastSeen"), QStringLiteral("2025-04-01T08:00:00.000Z")},
            {QStringLiteral("LastHandshake"), QStringLiteral("2025-04-24T23:59:00.000Z")},
        };

        PeerStatus peer;
        peer.updateFromJson(json);

        QVERIFY(peer.created().isValid());
        QCOMPARE(peer.created().date().year(), 2024);
        QCOMPARE(peer.created().date().month(), 1);
        QCOMPARE(peer.created().date().day(), 15);

        QVERIFY(peer.lastSeen().isValid());
        QCOMPARE(peer.lastSeen().date().year(), 2025);
    }

    static void parseZeroLastSeenBecomesCurrentTime()
    {
        // The Go daemon emits "0001-01-01T00:00:00Z" for unknown/never-seen peers.
        // The code maps this to QDateTime::currentDateTimeUtc() so QML can display "just now".
        QJsonObject json{
            {QStringLiteral("LastSeen"), QStringLiteral("0001-01-01T00:00:00Z")},
        };

        const QDateTime before = QDateTime::currentDateTimeUtc();
        PeerStatus peer;
        peer.updateFromJson(json);
        const QDateTime after = QDateTime::currentDateTimeUtc();

        // lastSeen must be between the two timestamps captured around the call
        QVERIFY(peer.lastSeen() >= before);
        QVERIFY(peer.lastSeen() <= after);
    }

    static void mullvadNodeDetectedFromTags()
    {
        QJsonObject jsonMullvad{
            {QStringLiteral("Tags"),
             QJsonArray{
                 QStringLiteral("tag:mullvad-exit-node"),
                 QStringLiteral("tag:other"),
             }},
        };
        QJsonObject jsonNonMullvad{
            {QStringLiteral("Tags"), QJsonArray{QStringLiteral("tag:exit-node")}},
        };
        QJsonObject jsonNoTags;

        PeerStatus peer;

        peer.updateFromJson(jsonMullvad);
        QCOMPARE(peer.mullvadNode(), true);

        peer.updateFromJson(jsonNonMullvad);
        QCOMPARE(peer.mullvadNode(), false);

        peer.updateFromJson(jsonNoTags);
        QCOMPARE(peer.mullvadNode(), false);
    }

    static void parseWithLocation()
    {
        static constexpr double longitude = 18.07;
        static constexpr double latitude = 59.33;
        static constexpr int priority = 10;

        QJsonObject locationJson{
            {QStringLiteral("Country"), QStringLiteral("Sweden")},
            {QStringLiteral("CountryCode"), QStringLiteral("SE")},
            {QStringLiteral("City"), QStringLiteral("Stockholm")},
            {QStringLiteral("CityCode"), QStringLiteral("sto")},
            {QStringLiteral("Latitude"), latitude},
            {QStringLiteral("Longitude"), longitude},
            {QStringLiteral("Priority"), priority},
        };
        QJsonObject json{{QStringLiteral("Location"), locationJson}};

        PeerStatus peer;
        peer.updateFromJson(json);

        QVERIFY(peer.location() != nullptr);
        QCOMPARE(peer.location()->country(), QStringLiteral("Sweden"));
        QCOMPARE(peer.location()->countryCode(), QStringLiteral("SE"));
        QCOMPARE(peer.location()->city(), QStringLiteral("Stockholm"));
        QCOMPARE(peer.location()->latitude(), latitude);
        QCOMPARE(peer.location()->longitude(), longitude);
        QCOMPARE(peer.location()->priority(), priority);
    }

    static void parseWithoutLocationYieldsNullptr()
    {
        QJsonObject json{{QStringLiteral("HostName"), QStringLiteral("no-location")}};

        PeerStatus peer;
        peer.updateFromJson(json);

        QCOMPARE(peer.location(), nullptr);
    }

    static void locationRemovedOnSubsequentUpdate()
    {
        QJsonObject withLocation{
            {QStringLiteral("Location"),
             QJsonObject{
                 {QStringLiteral("Country"), QStringLiteral("Germany")},
                 {QStringLiteral("CountryCode"), QStringLiteral("DE")},
             }},
        };
        QJsonObject withoutLocation{{QStringLiteral("HostName"), QStringLiteral("host")}};

        PeerStatus peer;
        peer.updateFromJson(withLocation);
        QVERIFY(peer.location() != nullptr);

        peer.updateFromJson(withoutLocation);
        // The old Location object is scheduled for deleteLater; the property is set to nullptr.
        QCOMPARE(peer.location(), nullptr);
    }

    static void parseSshHostKeys()
    {
        QJsonObject json{
            {QStringLiteral("sshHostKeys"),
             QJsonArray{
                 QStringLiteral("ecdsa-sha2-nistp256 AAAA..."),
                 QStringLiteral("ssh-ed25519 AAAA..."),
             }},
        };

        PeerStatus peer;
        peer.updateFromJson(json);

        QCOMPARE(peer.sshHostKeys().size(), 2);
        QVERIFY(peer.sshHostKeys().at(0).startsWith(QStringLiteral("ecdsa")));
    }

    static void parseEmptyJson()
    {
        QJsonObject json;
        PeerStatus peer;
        peer.updateFromJson(json);

        QCOMPARE(peer.id(), QString{});
        QCOMPARE(peer.online(), false);
        QCOMPARE(peer.exitNode(), false);
        QCOMPARE(peer.mullvadNode(), false);
        QCOMPARE(peer.receivedBytes(), static_cast<qint64>(0));
        QCOMPARE(peer.location(), nullptr);
    }

    static void taildropAvailableFollowsTargetStatus_data()
    {
        using enum TaildropTarget;

        // The column is an int rather than the enum's underlying type, so that codes outside of the enum's range can be tested as well.
        QTest::addColumn<int>("taildropTarget");
        QTest::addColumn<bool>("available");

        // Peers reporting Unknown are treated as potential targets, since older daemons do not report the status at all.
        QTest::newRow("Unknown") << taildropTargetCode(Unknown) << true;
        QTest::newRow("Available") << taildropTargetCode(Available) << true;
        QTest::newRow("NoNetmapAvailable") << taildropTargetCode(NoNetmapAvailable) << false;
        QTest::newRow("IpnStateNotRunning") << taildropTargetCode(IpnStateNotRunning) << false;
        QTest::newRow("MissingCapability") << taildropTargetCode(MissingCapability) << false;
        QTest::newRow("Offline") << taildropTargetCode(Offline) << false;
        QTest::newRow("NoPeerInfo") << taildropTargetCode(NoPeerInfo) << false;
        QTest::newRow("UnsupportedOs") << taildropTargetCode(UnsupportedOs) << false;
        QTest::newRow("NoPeerApi") << taildropTargetCode(NoPeerApi) << false;
        QTest::newRow("OwnedByOtherUser") << taildropTargetCode(OwnedByOtherUser) << false;
        // Codes this version does not know about (e.g. added by a newer daemon) fall back to Unknown
        QTest::newRow("unknown code above the range") << taildropTargetCode(OwnedByOtherUser) + 1 << true;
        QTest::newRow("negative code") << -1 << true;
    }

    static void taildropAvailableFollowsTargetStatus()
    {
        QFETCH(const int, taildropTarget);
        QFETCH(const bool, available);

        QJsonObject json = taildropTargetJson(taildropTarget);
        PeerStatus peer;
        peer.updateFromJson(json);

        QCOMPARE(peer.taildropAvailable(), available);
        // also reachable through the property system, which is what QML and the models use
        QCOMPARE(peer.property("taildropAvailable").toBool(), available);
    }

    static void taildropAvailableWithoutReportedStatus()
    {
        // Older daemons do not report the status at all
        QJsonObject json{{QStringLiteral("HostName"), QStringLiteral("old-daemon")}};
        PeerStatus peer;
        peer.updateFromJson(json);

        QCOMPARE(peer.taildropTargetStatus(), TaildropTarget::Unknown);
        QCOMPARE(peer.taildropAvailable(), true);
    }

    static void taildropAvailableNotifiesOnChange()
    {
        using enum TaildropTarget;

        PeerStatus peer;
        QJsonObject available = taildropTargetJson(Available);
        peer.updateFromJson(available);
        QVERIFY(peer.taildropAvailable());

        const QSignalSpy spy(&peer, &PeerStatus::taildropTargetStatusChanged);

        QJsonObject offline = taildropTargetJson(Offline);
        peer.updateFromJson(offline);
        QCOMPARE(spy.count(), 1);
        QVERIFY(!peer.taildropAvailable());

        QJsonObject availableAgain = taildropTargetJson(Available);
        peer.updateFromJson(availableAgain);
        QCOMPARE(spy.count(), 2);
        QVERIFY(peer.taildropAvailable());
    }

    static void taildropAvailableIsExposedAsModelRole()
    {
        // The peer list and the tray menu read the value through the role of the peer model, the tray menu looks it up by name.
        PeerStatus peer;
        PropertyListModel<PeerStatus, PropertyListModelOwnership::External> model;
        QJsonObject offline = taildropTargetJson(TaildropTarget::Offline);
        peer.updateFromJson(offline);
        model.addItem(&peer);

        const int role = model.roleIndexForProperty("taildropAvailable");
        QVERIFY(role != -1);
        QCOMPARE(model.data(model.index(0), role).toBool(), false);

        QJsonObject available = taildropTargetJson(TaildropTarget::Available);
        peer.updateFromJson(available);
        model.notifyItemChanged(&peer);
        QCOMPARE(model.data(model.index(0), role).toBool(), true);
    }
};

}

QTEST_GUILESS_MAIN(TestPeerStatus)
#include "test_peer_status.moc"
