#include "status.hpp"

#include <QByteArray>
#include <QDebug>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonValue>
#include <QJsonValueRef>
#include <QKeyValueIterator>
#include <QLoggingCategory>
#include <QMap>
#include <QMutexLocker>
#include <QSet>
#include <QStringLiteral>
#include <QVariant>
#include <cstdlib>
#include <memory>
#include <optional>
#include <utility>

#include "exit_node_status.hpp"
#include "libktailctl_wrapper.h"
#include "logging_tailscale_status.hpp"
#include "mullvad_exit_node_model.hpp"
#include "peer_status.hpp"
#include "self_hosted_exit_node_model.hpp"
#include "tailnet_status.hpp"
#include "tailscale/go_buffer.hpp"

namespace
{
auto parseBackendState(const QString &str) -> Status::BackendState
{
    using enum Status::BackendState;
    if (str == QStringLiteral("NoState")) {
        return NoState;
    }
    if (str == QStringLiteral("NeedsLogin")) {
        return NeedsLogin;
    }
    if (str == QStringLiteral("NeedsMachineAuth")) {
        return NeedsMachineAuth;
    }
    if (str == QStringLiteral("Stopped")) {
        return Stopped;
    }
    if (str == QStringLiteral("Starting")) {
        return Starting;
    }
    if (str == QStringLiteral("Running")) {
        return Running;
    }
    qCCritical(Logging::Tailscale::Status) << "Unknown BackendState value:" << str;
    return NoState;
}

// Creates, updates or (if the key is missing from the JSON) removes a child object that mirrors a JSON sub-object.
template<typename Child, typename Property>
void updateChild(QJsonObject &json, const QString &key, Property &property, QObject *parent)
{
    if (!json.contains(key)) [[unlikely]] {
        if (property.value() != nullptr) {
            property.value()->deleteLater();
            property = nullptr;
        }
        return;
    }

    auto childJson = json.take(key).toObject();
    if (property.value() == nullptr) [[unlikely]] {
        property = new Child(parent);
    }
    property.value()->updateFromJson(childJson);
}

void upsertPeer(const QString &peerId, QJsonObject &peerJson, QMap<QString, PeerStatus *> &peers, PeerModel *model, QObject *parent)
{
    auto pos = peers.find(peerId);
    const bool isNew = pos == peers.end();
    if (isNew) [[unlikely]] {
        pos = peers.insert(peerId, new PeerStatus(parent));
    }
    pos.value()->updateFromJson(peerJson);
    if (isNew) [[unlikely]] {
        model->addItem(pos.value());
    } else {
        model->notifyItemChanged(pos.value());
    }
}

void removePeer(const QString &peerId, QMap<QString, PeerStatus *> &peers, PeerModel *model)
{
    auto pos = peers.find(peerId);
    if (pos == peers.end()) [[unlikely]] {
        // This should not happen
        return;
    }
    model->removeItem(model->indexOf(pos.value()));
    pos.value()->deleteLater();
    peers.erase(pos);
}

void updatePeers(QJsonObject &json, QMap<QString, PeerStatus *> &peers, PeerModel *model, QObject *parent)
{
    if (!json.contains(QStringLiteral("Peer"))) [[unlikely]] {
        model->clear();
        for (auto *peer : std::as_const(peers)) {
            peer->deleteLater();
        }
        peers.clear();
        return;
    }

    auto peerJson = json.take(QStringLiteral("Peer")).toObject();
    QSet peersToRemove(peers.keyBegin(), peers.keyEnd());
    for (auto [_id, data] : peerJson.asKeyValueRange()) {
        auto obj = data.toObject();
        const auto peerId = obj.value(QStringLiteral("ID")).toString();
        upsertPeer(peerId, obj, peers, model, parent);
        peersToRemove.remove(peerId);
    }
    for (const auto &peerId : peersToRemove) {
        removePeer(peerId, peers, model);
    }
}

// Fetches and parses the status JSON from the Go wrapper, logs and returns nothing on failure.
auto readStatusJson() -> std::optional<QJsonObject>
{
    const std::unique_ptr<char, decltype(&free)> json_str(tailscaleStatus(), &free);
    if (!json_str) {
        qCWarning(Logging::Tailscale::Status) << "Failed to get tailscale status (access denied)";
        return std::nullopt;
    }

    const QByteArray json_buffer = goCStringToByteArray(json_str.get());
    QJsonParseError error;
    const QJsonDocument json = QJsonDocument::fromJson(json_buffer, &error);
    if (error.error != QJsonParseError::NoError) {
        qCCritical(Logging::Tailscale::Status) << error.errorString();
        return std::nullopt;
    }
    return json.object();
}

auto readSuggestedExitNodeId() -> QString
{
    const std::unique_ptr<char, decltype(&free)> suggested(tailscaleSuggestExitNode(), &free);
    if (suggested && *suggested != '\0') {
        return QString::fromUtf8(suggested.get());
    }
    return {};
}
} // anonymous namespace

Status::Status(QObject *parent)
    : QObject(parent)
    , mPeerModel(new PeerModel(this))
    , mMullvadExitNodeModel(new MullvadExitNodeModel(mPeerModel, this))
    , mSelfHostedExitNodeModel(new SelfHostedExitNodeModel(mPeerModel, this))
{
    refresh();
}

auto Status::peerWithId(const QString &peerId) const noexcept -> PeerStatus *
{
    if (mSelf != nullptr) [[likely]] {
        if (mSelf->id() == peerId) {
            return mSelf;
        }
    }
    const auto pos = mPeers.find(peerId);
    if (pos == mPeers.end()) [[unlikely]] {
        return nullptr;
    }
    return pos.value();
}

void Status::refresh()
{
    bool emitBackendStateChanged = false;
    bool emitExitNodeStatusChanged = false;
    bool emitDaemonRunningChanged = false;

    {
        const QMutexLocker lock(&mMutex);

        if (tailscaleDaemonRunning() == 0) {
            emitBackendStateChanged = mDaemonRunning; // daemon just stopped
            emitDaemonRunningChanged = mDaemonRunning;
            mDaemonRunning = false;
            qCWarning(Logging::Tailscale::Status) << "Failed to get tailscale status (daemon not running)";
        } else {
            emitDaemonRunningChanged = !mDaemonRunning; // daemon just (re)started
            mDaemonRunning = true;

            if (auto json = readStatusJson()) {
                auto *const oldExitNodeStatus = mExitNodeStatus.value();

                updateFromJson(*json);

                emitExitNodeStatusChanged = (mExitNodeStatus.value() != oldExitNodeStatus);
                mSuggestedExitNodeId = readSuggestedExitNodeId();

                qCDebug(Logging::Tailscale::Status) << "Status refreshed";
            }
        }
    }

    if (emitBackendStateChanged) {
        qCDebug(Logging::Tailscale::Status) << "Emitting backendStateChanged";
        Q_EMIT backendStateChanged();
    }
    if (emitExitNodeStatusChanged) {
        qCDebug(Logging::Tailscale::Status) << "Emitting exitNodeStatusChanged";
        Q_EMIT exitNodeStatusChanged();
    }
    if (emitDaemonRunningChanged) {
        qCDebug(Logging::Tailscale::Status) << "Emitting daemonRunningChanged";
        Q_EMIT daemonRunningChanged();
    }
}

void Status::updateFromJson(QJsonObject &json)
{
    mVersion = json.take(QStringLiteral("Version")).toString();
    mIsTun = json.take(QStringLiteral("TUN")).toBool();

    const auto oldBackendState = mBackendState.value();
    mBackendState = parseBackendState(json.take(QStringLiteral("BackendState")).toString());
    qCDebug(Logging::Tailscale::Status) << "BackendState:" << oldBackendState << "->" << mBackendState.value();
    if (mBackendState.value() != oldBackendState) {
        Q_EMIT backendStateChanged();
    }

    mHaveNodeKey = json.take(QStringLiteral("HaveNodeKey")).toBool();
    mAuthUrl = json.take(QStringLiteral("AuthUrl")).toString();
    mTailscaleIps = json.take(QStringLiteral("TailscaleIps")).toVariant().toStringList();

    updateChild<PeerStatus>(json, QStringLiteral("Self"), mSelf, this);
    updateChild<ExitNodeStatus>(json, QStringLiteral("ExitNodeStatus"), mExitNodeStatus, this);

    mHealth = json.take(QStringLiteral("Health")).toVariant().toStringList();
    updateChild<TailnetStatus>(json, QStringLiteral("CurrentTailnet"), mCurrentTailnet, this);

    updatePeers(json, mPeers, mPeerModel, this);
}
