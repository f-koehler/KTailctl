import org.kde.kirigamiaddons.formcard as FormCard
import org.fkoehler.KTailctl as KTailctl
import org.kde.kirigami as Kirigami
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQml.Models

FormCard.FormCardPage {
    id: page
    property KTailctl.PeerStatus peer: KTailctl.Tailscale.status.self

    title: peer?.hostName ?? ""

    // Whether this page shows our own node; pinging your own Tailscale IP is a
    // local no-op, so the ping section is hidden in that case.
    readonly property bool isSelf: (peer && KTailctl.Tailscale.status.self) ? (peer.peerId === KTailctl.Tailscale.status.self.peerId) : false
    // First Tailscale IP of the peer; the target for pinging.
    readonly property string pingAddress: (peer?.tailscaleIps?.length ?? 0) > 0 ? peer.tailscaleIps[0] : ""
    readonly property bool pingAvailable: !isSelf && pingAddress !== ""
    // Whether files can be sent to this peer via Taildrop
    readonly property bool taildropAvailable: !isSelf && (peer?.taildropAvailable ?? false)
    readonly property bool taildropVisible: taildropAvailable || transferRepeater.count > 0
    // Lazily created, cached per-address Pinger (see Tailscale::pinger).
    readonly property var pinger: pingAvailable ? KTailctl.Tailscale.pinger(pingAddress) : null

    property var activePinger: null
    onPingerChanged: {
        if (activePinger && activePinger !== pinger) {
            activePinger.stop();
        }
        activePinger = pinger;
    }
    Component.onDestruction: {
        if (activePinger) {
            activePinger.stop();
        }
    }
    Connections {
        target: page.Window.window
        function onVisibleChanged(): void {
            if (!page.Window.window.visible && page.activePinger) {
                page.activePinger.stop();
            }
        }
    }

    // Bumped on the status-refresh cadence so the relative ping timestamp keeps
    // reformatting (e.g. "just now" → "1 minutes ago") even while paused.
    property int pingClock: 0
    Timer {
        interval: KTailctl.Config.refreshInterval
        running: page.pingAvailable
        repeat: true
        onTriggered: page.pingClock += 1
    }

    signal closeRequested

    actions: [
        Kirigami.Action {
            icon.name: "dialog-close"
            text: "Close"
            onTriggered: page.closeRequested()
        }
    ]

    KTailctl.DaemonError {}

    KTailctl.OperatorWarning {}

    KTailctl.AuthError {}

    FormCard.FormHeader {
        title: "Addresses"
    }

    FormCard.FormCard {
        Repeater {
            id: repeaterIps
            model: page.peer.tailscaleIps

            ColumnLayout {
                FormCard.FormButtonDelegate {
                    text: modelData
                    trailingLogo.source: "edit-copy"
                    onClicked: {
                        KTailctl.Util.setClipboardText(modelData);
                    }
                }
            }
        }
    }

    FormCard.FormHeader {
        visible: page.pingAvailable
        title: "Ping"
    }

    FormCard.FormCard {
        visible: page.pingAvailable

        FormCard.AbstractFormDelegate {
            background: null
            contentItem: ColumnLayout {
                spacing: Kirigami.Units.largeSpacing

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.largeSpacing

                    Button {
                        icon.name: (page.pinger && page.pinger.running) ? "media-playback-stop" : "media-playback-start"
                        text: (page.pinger && page.pinger.running) ? "Stop" : "Start"
                        onClicked: {
                            if (page.pinger) {
                                page.pinger.toggle();
                            }
                        }
                    }

                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignRight
                        elide: Text.ElideRight
                        color: (page.pinger && page.pinger.hasResult && !page.pinger.lastSuccess) ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.textColor
                        // The pingClock argument forces this binding to re-run on the
                        // refresh cadence so the relative timestamp stays current.
                        text: formatPingStatus(page.pingClock)

                        function formatPingStatus(clock: int): string {
                            const p = page.pinger;
                            if (!p) {
                                return "";
                            }
                            if (!p.hasResult) {
                                return p.running ? "Pinging…" : "Not pinged yet";
                            }
                            const when = KTailctl.Util.formatDurationHumanReadable(p.lastTime);
                            if (p.lastSuccess) {
                                return p.lastLatencyMs.toFixed(1) + " ms via " + p.lastVia + " · " + when;
                            }
                            return (p.lastError !== "" ? p.lastError : "no reply") + " · " + when;
                        }
                    }
                }

                KTailctl.PingGraph {
                    Layout.fillWidth: true
                    implicitHeight: Kirigami.Units.gridUnit * 6
                    pinger: page.pinger
                    visible: page.pinger && (page.pinger.running || page.pinger.hasResult)
                }
            }
        }
    }

    FormCard.FormHeader {
        visible: !page.isSelf
        title: "Traffic"
    }

    FormCard.FormCard {
        visible: !page.isSelf

        FormCard.AbstractFormDelegate {
            background: null
            contentItem: ColumnLayout {
                spacing: Kirigami.Units.largeSpacing

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.largeSpacing

                    Label {
                        Layout.fillWidth: true
                        color: trafficGraph.uploadColor
                        text: "↑ " + page.formatTraffic(page.peer?.transmitRates, page.peer?.transmittedBytes)
                    }

                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignRight
                        color: trafficGraph.downloadColor
                        text: "↓ " + page.formatTraffic(page.peer?.receiveRates, page.peer?.receivedBytes)
                    }
                }

                KTailctl.TrafficGraph {
                    id: trafficGraph
                    Layout.fillWidth: true
                    peer: page.peer
                }
            }
        }
    }

    // Latest rate, if there is one, and the total byte count.
    function formatTraffic(rates: var, total: var): string {
        const rate = rates?.length ? rates[rates.length - 1] : -1;
        const totalText = Qt.locale().formattedDataSize(total ?? 0, 1, Locale.DataSizeSIFormat) + " total";
        return rate < 0 ? totalText : trafficGraph.formatRate(rate) + " · " + totalText;
    }

    FormCard.FormHeader {
        visible: page.taildropVisible
        title: "Taildrop"
    }
    // Wraps the card so files can also be dropped onto it, e.g. from a file manager.
    DropArea {
        id: sendFilesDropArea
        visible: page.taildropVisible
        keys: ["text/uri-list"]

        Layout.fillWidth: true
        implicitWidth: sendFilesCard.implicitWidth
        implicitHeight: sendFilesCard.implicitHeight

        // Sending copies files to the remote -> reject move-only sources.
        onEntered: drag => {
            drag.accepted = page.taildropAvailable && (drag.supportedActions & Qt.CopyAction) !== 0;
        }

        onDropped: drop => {
            if (!drop.hasUrls) {
                return;
            }
            drop.accept(Qt.CopyAction);
            page.sendFileUrls(drop.urls);
        }

        FormCard.FormCard {
            id: sendFilesCard
            anchors.fill: parent
            autoSeparators: true

            FormCard.FormButtonDelegate {
                id: sendFiles
                visible: page.taildropAvailable
                text: "Send files"
                description: "Select files to send or drag&drop them here"
                trailingLogo.source: "fileopen"
                onClicked: sendFilesDialog.open()
            }

            // One progress bar per running transfer to this peer. Finished transfers
            // leave the model, so their rows disappear on their own. Failed ones stay
            // until they are dismissed.
            Repeater {
                id: transferRepeater
                model: SortFilterProxyModel {
                    model: KTailctl.Tailscale.taildropSender.jobModel
                    filters: ValueFilter {
                        roleName: "peerId"
                        value: page.peer?.peerId ?? ""
                    }
                }

                // FormCard has no progress delegate, so build one like the Ping and Tags rows.
                delegate: FormCard.AbstractFormDelegate {
                    id: transfer

                    // The Taildrop::SendJob itself, needed to cancel or dismiss it
                    required property var self
                    required property string currentFileName
                    required property int fileCount
                    required property int filesSent
                    required property double progress
                    required property bool failed
                    required property string errorMessage

                    readonly property int percent: Math.round(progress * 100)

                    background: null
                    contentItem: RowLayout {
                        spacing: Kirigami.Units.largeSpacing

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: Kirigami.Units.smallSpacing

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: Kirigami.Units.largeSpacing

                                Label {
                                    Layout.fillWidth: true
                                    text: transfer.currentFileName
                                    // File names and error messages are shown as they are, never as rich text
                                    textFormat: Text.PlainText
                                    elide: Text.ElideMiddle
                                }

                                Label {
                                    // filesSent counts the finished files, the current one is the next
                                    text: (transfer.fileCount > 1 ? "File " + Math.min(transfer.filesSent + 1, transfer.fileCount) + " of " + transfer.fileCount + " · " : "") + (transfer.failed ? "Failed" : transfer.percent + "%")
                                    color: transfer.failed ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.disabledTextColor
                                }
                            }

                            ProgressBar {
                                visible: !transfer.failed
                                Layout.fillWidth: true
                                from: 0
                                to: 1
                                value: transfer.progress
                            }

                            Label {
                                visible: transfer.failed
                                Layout.fillWidth: true
                                text: transfer.errorMessage
                                textFormat: Text.PlainText
                                wrapMode: Text.Wrap
                                maximumLineCount: 3
                                elide: Text.ElideRight
                                color: Kirigami.Theme.negativeTextColor
                            }
                        }

                        // Cancels a running transfer, or removes a failed one
                        ToolButton {
                            icon.name: transfer.failed ? "dialog-close" : "process-stop"
                            text: transfer.failed ? "Dismiss" : "Cancel transfer"
                            display: AbstractButton.IconOnly
                            ToolTip.visible: hovered
                            ToolTip.text: text
                            ToolTip.delay: Kirigami.Units.toolTipDelay
                            onClicked: {
                                if (transfer.failed) {
                                    transfer.self.dismiss();
                                } else {
                                    transfer.self.cancel();
                                }
                            }
                        }
                    }
                }
            }
        }

        // Visual feedback for drag&drop
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.min(parent.width, sendFilesCard.maximumWidth)
            height: parent.height
            radius: sendFilesCard.cardWidthRestricted ? Kirigami.Units.cornerRadius : 0
            visible: sendFilesDropArea.containsDrag
            color: Qt.alpha(Kirigami.Theme.highlightColor, 0.2)
            border.width: 2
            border.color: Kirigami.Theme.highlightColor
        }
    }

    function sendFileUrls(urls: var): void {
        KTailctl.Tailscale.taildropSender.sendFileUrls(page.peer.peerId, page.peer.hostName, urls);
    }

    FileDialog {
        id: sendFilesDialog
        title: "Send files to " + (page.peer?.hostName ?? "")
        fileMode: FileDialog.OpenFiles
        parentWindow: page.Window.window
        onAccepted: page.sendFileUrls(selectedFiles)
    }

    FormCard.FormHeader {
        visible: (peer?.tags?.length ?? 0) > 0
        title: "Tags"
    }

    FormCard.FormCard {

        visible: (peer?.tags?.length ?? 0) > 0

        FormCard.AbstractFormDelegate {
            background: null
            contentItem: Flow {
                spacing: Kirigami.Units.smallSpacing
                Repeater {
                    model: peer?.tags ?? []
                    Kirigami.Chip {
                        text: modelData
                        closable: false
                        onClicked: KTailctl.Util.setClipboardText(modelData)
                        checkable: false
                    }
                }
            }
        }
    }

    FormCard.FormHeader {
        title: "Identity"
    }

    FormCard.FormCard {
        FormCard.FormButtonDelegate {
            id: peerId
            text: peer?.peerId ?? ""
            description: "Node ID"
            trailingLogo.source: "edit-copy"
            onClicked: {
                KTailctl.Util.setClipboardText(peer.peerId);
            }
        }

        FormCard.FormButtonDelegate {
            id: publicKey
            text: peer?.publicKey ?? ""
            description: "Public Key"
            trailingLogo.source: "edit-copy"
            onClicked: {
                KTailctl.Util.setClipboardText(peer.publicKey);
            }
        }

        FormCard.FormButtonDelegate {
            id: dnsName
            text: peer?.dnsName ?? ""
            description: "DNS Name"
            trailingLogo.source: "edit-copy"
            onClicked: {
                KTailctl.Util.setClipboardText(peer.dnsName);
            }
        }

        FormCard.FormButtonDelegate {
            id: hostName
            text: peer?.hostName ?? ""
            description: "Host Name"
            trailingLogo.source: "edit-copy"
            onClicked: {
                KTailctl.Util.setClipboardText(peer.hostName);
            }
        }

        FormCard.FormButtonDelegate {
            id: os
            visible: peer?.os
            text: peer?.os ?? ""
            description: "Operating System"
            trailingLogo.source: "edit-copy"
            onClicked: {
                KTailctl.Util.setClipboardText(peer.os);
            }
        }

        FormCard.FormButtonDelegate {
            id: created
            visible: peer?.created && !isNaN(peer.created)
            text: KTailctl.Util.formatDurationHumanReadable(peer?.created)
            description: "Created"
            trailingLogo.source: "edit-copy"
            onClicked: {
                KTailctl.Util.setClipboardText(peer.created.toISOString());
            }
        }

        FormCard.FormButtonDelegate {
            id: lastSeen
            visible: peer?.lastSeen && !isNaN(peer.lastSeen)
            text: KTailctl.Util.formatDurationHumanReadable(peer?.lastSeen)
            description: "Last Seen"
            trailingLogo.source: "edit-copy"
            onClicked: {
                KTailctl.Util.setClipboardText(peer.lastSeen.toISOString());
            }
        }

        FormCard.FormLinkDelegate {
            id: adminPanelUrl
            url: (peer?.tailscaleIps?.length ?? 0) > 0 ? "https://login.tailscale.com/admin/machines/" + peer.tailscaleIps[0] : "https://login.tailscale.com/admin/machines/"
            text: adminPanelUrl.url
            description: "Admin Panel"
        }
    }

    FormCard.FormHeader {
        title: "Primary Routes"
    }

    FormCard.FormCard {
        visible: peer.primaryRoutes.length == 0
        FormCard.FormTextDelegate {
            text: "None"
        }
    }
    FormCard.FormCard {
        visible: peer.primaryRoutes.length > 0
        Repeater {
            id: repeaterRoutes
            model: peer.primaryRoutes

            ColumnLayout {
                FormCard.FormButtonDelegate {
                    text: modelData
                    trailingLogo.source: "edit-copy"
                    onClicked: {
                        KTailctl.Util.setClipboardText(modelData);
                    }
                }
            }
        }
    }

    FormCard.FormHeader {
        visible: peer.location !== null
        title: "Location"
    }

    FormCard.FormCard {
        visible: peer.location !== null
        FormCard.FormButtonDelegate {
            id: country
            text: peer.location?.country + " (" + peer.location?.countryCode + ")"
            description: "Country (Country Code)"
            leading: Kirigami.Icon {
                source: "qrc:/country-flags/country-flag-" + peer.location?.countryCode.toLowerCase()
            }
            trailingLogo.source: "edit-copy"
            onClicked: {
                KTailctl.Util.setClipboardText(peer.location.country);
            }
        }

        FormCard.FormButtonDelegate {
            id: city
            text: peer.location?.city + " (" + peer.location?.cityCode + ")"
            description: "City (City Code)"
            trailingLogo.source: "edit-copy"
            onClicked: {
                KTailctl.Util.setClipboardText(peer.location.city);
            }
        }

        FormCard.FormButtonDelegate {
            id: latitude
            text: peer?.location?.latitude
            description: "Latitude"
            trailingLogo.source: "edit-copy"
            onClicked: {
                KTailctl.Util.setClipboardText(peer.location.latitude);
            }
        }

        FormCard.FormButtonDelegate {
            id: longitude
            text: peer?.location?.longitude
            description: "Longitude"
            trailingLogo.source: "edit-copy"
            onClicked: {
                KTailctl.Util.setClipboardText(peer.location.longitude);
            }
        }

        FormCard.FormButtonDelegate {
            id: priority
            text: peer?.location?.priority
            description: "Priority"
            trailingLogo.source: "edit-copy"
            onClicked: {
                KTailctl.Util.setClipboardText(peer.location.priority);
            }
        }
    }
}
