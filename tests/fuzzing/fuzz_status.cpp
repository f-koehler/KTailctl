// Fuzz test for the status snapshot pipeline (target #1 in docs/fuzzing.md):
//
//   tailscaleStatus()          <- stubbed, see test_status_wrapper_stub.cpp
//     -> Status::refresh()
//     -> QJsonDocument::fromJson
//     -> Status::updateFromJson -> PeerStatus / Location / ExitNodeStatus / ...
//     -> PeerModel, MullvadExitNodeModel, SelfHostedExitNodeModel
//
// How to read this file:
//   * FUZZ_TEST_F(...) at the bottom registers a "property": a function that must hold for *every* input.
//     FuzzTest calls it over and over with generated inputs (here: lists of JSON documents).
//   * The function does not know the "right" answer for random input, so it checks properties
//     that must hold regardless: nothing crashes (sanitizers help), Qt's model contract is respected,
//     and the result agrees with a deliberately simple re-computation from the input (an "oracle").
#include <fuzztest/fuzztest.h>
#include <gtest/gtest.h>

#include <QAbstractItemModelTester>
#include <QCoreApplication>
#include <QEvent>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QSet>
#include <QString>
#include <Qt>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "tailscale/status/peer_status.hpp"
#include "tailscale/status/status.hpp"

// Provided by tests/tailscale/status/test_status_wrapper_stub.cpp: replaces the Go functions
// (tailscaleStatus, ...) so that Status::refresh() "talks" to us instead of to tailscaled.
extern "C" {
void stub_set_status_json(const char *json);
void stub_reset();
}

namespace
{

// A realistic `tailscale status --json` snapshot: self, a regular peer, a Mullvad exit node.
// Upper bound for one generated document; FuzzTest's default for strings (32 bytes) is far too small.
constexpr std::size_t kMaxDocumentBytes = 1U << 14U;

constexpr const char *kStatusWithPeers = R"json({
  "Version": "1.80.0", "TUN": true, "BackendState": "Running", "HaveNodeKey": true,
  "AuthUrl": "", "TailscaleIps": ["100.64.0.1"],
  "Self": {"ID": "nAAAAAAAAAAAAAAAA", "HostName": "laptop", "Online": true, "TailscaleIPs": ["100.64.0.1"]},
  "ExitNodeStatus": {"ID": "nGrHAyXRy211CNTRL", "Online": true, "TailscaleIPs": ["100.64.0.9/32"]},
  "Health": ["something is wrong"],
  "CurrentTailnet": {"Name": "example.org", "MagicDnsSuffix": "example-tailnet.ts.net", "MagicDnsEnabled": true},
  "Peer": {
    "nodekey:bbbb": {"ID": "nBBBBBBBBBBBBBBBB", "HostName": "workstation", "DNSName": "workstation.example-tailnet.ts.net.",
                     "Online": false, "Tags": ["tag:server"], "Created": "2024-01-02T03:04:05.678Z",
                     "LastSeen": "0001-01-01T00:00:00Z", "TaildropTarget": 0},
    "nodekey:07c5": {"ID": "nGrHAyXRy211CNTRL", "HostName": "se-got-wg-101", "DNSName": "se-got-wg-101.mullvad.ts.net.",
                     "Online": true, "ExitNode": true, "ExitNodeOption": true, "Tags": ["tag:mullvad-exit-node"],
                     "Location": {"Country": "Sweden", "CountryCode": "SE", "City": "Gothenburg", "CityCode": "GOT",
                                  "Latitude": 57.7, "Longitude": 11.9, "Priority": 100}}
  }
})json";

// The same daemon after all peers (and the exit node) went away: the Go side omits the empty "Peer" map entirely.
constexpr const char *kStatusWithoutPeers = R"json({
  "Version": "1.80.0", "BackendState": "Running", "HaveNodeKey": true,
  "Self": {"ID": "nAAAAAAAAAAAAAAAA", "HostName": "laptop", "Online": true}
})json";

// Fixture: constructed once for the whole fuzz run, then reused for every input.
// This is the place for expensive one-time setup, like creating the Qt application object.
class StatusFuzzTest
{
public:
    StatusFuzzTest()
        : mApp(std::make_unique<QCoreApplication>(mArgc, mArgv.data()))
    {
    }

    // The property under test. `documents` simulates successive answers of tailscaled to our polling,
    // so that the add / update / remove paths for peers are exercised on one long-lived Status object.
    // FUZZ_TEST_F needs a non-static member function, even though the property itself uses no fixture state.
    // NOLINTNEXTLINE(readability-convert-member-functions-to-static)
    void RefreshNeverCorruptsState(const std::vector<std::string> &documents)
    {
        stub_reset();
        Status status; // the constructor calls refresh() once and sees the stub's default "{}"

        // QAbstractItemModelTester checks that the models obey Qt's model/view rules
        // (row counts match the signals, valid indexes, ...). Fatal = abort, which the fuzzer reports as a crash.
        const QAbstractItemModelTester peerModelChecker(status.peerModel(), QAbstractItemModelTester::FailureReportingMode::Fatal);
        const QAbstractItemModelTester mullvadModelChecker(status.mullvadExitNodeModel(), QAbstractItemModelTester::FailureReportingMode::Fatal);
        const QAbstractItemModelTester selfHostedModelChecker(status.selfHostedExitNodeModel(), QAbstractItemModelTester::FailureReportingMode::Fatal);

        Expected expected; // what we believe the status should look like after the last *valid* document
        for (const std::string &document : documents) {
            // The real FFI hands us a NUL-terminated C string, so everything after an embedded NUL is invisible.
            // Cutting here keeps the oracle below in sync with what Status actually sees.
            const std::string visible = document.substr(0, document.find('\0'));

            stub_set_status_json(visible.c_str());
            status.refresh();
            // Status calls deleteLater() on removed peers. Run those now so that "removed" really means gone.
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

            if (const auto parsed = Expected::fromJson(visible)) {
                expected = *parsed;
            } // else: Status must ignore an unparsable document and keep its previous state

            checkAgainst(expected, status);
        }
    }

private:
    // What the harness expects, computed independently and naively from the document text.
    struct Expected {
        bool hasSelf = false;
        QSet<QString> peerIds;

        static auto fromJson(const std::string &text) -> std::optional<Expected>
        {
            QJsonParseError error;
            const auto document = QJsonDocument::fromJson(QByteArray::fromStdString(text), &error);
            if (error.error != QJsonParseError::NoError) {
                return std::nullopt;
            }
            const QJsonObject root = document.object(); // a valid but non-object document counts as "{}"

            Expected result;
            result.hasSelf = root.contains(QStringLiteral("Self"));
            // Peers are keyed by their "ID" field, not by the JSON key, so duplicate IDs collapse into one peer.
            for (const auto &peer : root.value(QStringLiteral("Peer")).toObject()) {
                result.peerIds.insert(peer.toObject().value(QStringLiteral("ID")).toString());
            }
            return result;
        }
    };

    static void checkAgainst(const Expected &expected, const Status &status)
    {
        const int peerCount = status.peerModel()->rowCount({});

        EXPECT_EQ(peerCount, expected.peerIds.size());
        EXPECT_EQ(status.self() != nullptr, expected.hasSelf);
        for (const QString &peerId : expected.peerIds) {
            EXPECT_NE(status.peerWithId(peerId), nullptr) << "peer missing: " << peerId.toStdString();
        }

        // Lifecycle: every PeerStatus owned by Status must be reachable (in the model, or as `self`).
        // Anything else is an orphan that stays alive until Status itself is destroyed.
        const int ownedPeers = static_cast<int>(status.findChildren<PeerStatus *>(Qt::FindDirectChildrenOnly).size());
        EXPECT_EQ(ownedPeers, peerCount + (status.self() != nullptr ? 1 : 0)) << "orphaned PeerStatus objects";
    }

    // QCoreApplication wants argc/argv to outlive it.
    int mArgc = 1;
    std::string mArg0 = "fuzz_status";
    std::vector<char *> mArgv{mArg0.data(), nullptr};
    std::unique_ptr<QCoreApplication> mApp;
};

// Keys that appear in the status JSON. Handed to the mutator as a dictionary so it can splice real key names
// into documents instead of having to guess them byte by byte. MaxSize: FuzzTest's default cap for strings
// is tiny (32 bytes), far below the size of a real status document.
auto statusJsonText() -> fuzztest::Domain<std::string>
{
    return fuzztest::String()
        .WithMaxSize(kMaxDocumentBytes)
        .WithDictionary({
            "Version",
            "TUN",
            "BackendState",
            "HaveNodeKey",
            "AuthUrl",
            "TailscaleIps",
            "TailscaleIPs",
            "Self",
            "ExitNodeStatus",
            "Health",
            "CurrentTailnet",
            "Peer",
            "ID",
            "PublicKey",
            "HostName",
            "DNSName",
            "OS",
            "UserId",
            "Tags",
            "tag:mullvad-exit-node",
            "Location",
            "Country",
            "CountryCode",
            "City",
            "CityCode",
            "Latitude",
            "Longitude",
            "Priority",
            "Online",
            "ExitNode",
            "ExitNodeOption",
            "Created",
            "LastSeen",
            "LastWrite",
            "LastHandshake",
            "TaildropTarget",
            "Running",
            "Stopped",
            "NeedsLogin",
            "0001-01-01T00:00:00Z",
            "Name",
            "MagicDnsSuffix",
            "MagicDnsEnabled",
            "Addresses",
            "AllowedIPs",
            "PrimaryRoutes",
            "{",
            "}",
            "[",
            "]",
            "null",
            "true",
            "\"",
        });
}

// Starting points for the mutator. Each seed is one complete input: a list of documents fed in order.
auto statusSeeds() -> std::vector<std::tuple<std::vector<std::string>>>
{
    const std::string withPeers = kStatusWithPeers;
    const std::string withoutPeers = kStatusWithoutPeers;
    return {
        std::make_tuple(std::vector<std::string>{withPeers}),
        std::make_tuple(std::vector<std::string>{withPeers, withoutPeers}), // peers disappear again
        std::make_tuple(std::vector<std::string>{withoutPeers, withPeers, withPeers}), // peers appear, then get updated in place
    };
}

} // namespace

FUZZ_TEST_F(StatusFuzzTest, RefreshNeverCorruptsState).WithDomains(fuzztest::VectorOf(statusJsonText()).WithMinSize(1).WithMaxSize(3)).WithSeeds(statusSeeds());
