pragma ComponentBehavior: Bound

import QtQuick.Controls as QQC2
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQuick
import org.kde.kirigami as Kirigami
import org.fkoehler.KTailctl as KTailctl
import org.kde.kirigamiaddons.formcard as FormCard

Kirigami.ScrollablePage {
    id: page

    title: "Taildrop Receive"

    Layout.fillWidth: true

    readonly property bool isOperator: {
        const op = KTailctl.Tailscale.preferences.operatorUser;
        return op !== "" && op === KTailctl.Util.systemUser();
    }

    component ReceiveJobDelegate: QQC2.ItemDelegate {
        id: row

        property string nodeId: ""
        property string label: ""
        property string sublabel: ""
        property string iconSource: "network-vpn"

        highlighted: page.selectedId === nodeId
        onClicked: page.showNode(nodeId)

        contentItem: RowLayout {
            spacing: Kirigami.Units.largeSpacing

            Kirigami.Icon {
                source: row.iconSource
                implicitWidth: Kirigami.Units.iconSizes.smallMedium
                implicitHeight: Kirigami.Units.iconSizes.smallMedium
            }

            QQC2.Label {
                text: row.label
                elide: Text.ElideRight
                Layout.maximumWidth: Kirigami.Units.gridUnit * 18
            }

            // Location sublabel: fills remaining space and elides when too long.
            QQC2.Label {
                visible: row.sublabel !== ""
                text: row.sublabel
                elide: Text.ElideRight
                opacity: 0.7
                Layout.fillWidth: true
            }

            // Spacer when there is no sublabel, to keep the switch right-aligned.
            Item {
                visible: row.sublabel === ""
                Layout.fillWidth: true
            }

            QQC2.Switch {
                id: enableSwitch
                enabled: page.isOperator

                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                QQC2.ToolTip.text: checked ? "Disable exit node" : "Enable exit node"
                QQC2.ToolTip.visible: hovered

                onToggled: {
                    // `checked` has already been flipped by the control.
                    KTailctl.Tailscale.preferences.exitNodeId = checked ? row.nodeId : "";
                }

                // Keep in sync with the active exit node even when it changes
                // elsewhere (other rows, the settings switch, tray, ...).
                Binding {
                    target: enableSwitch
                    property: "checked"
                    value: KTailctl.Tailscale.preferences.exitNodeId === row.nodeId
                }
            }
        }
    }

    ListView {
        id: nodeListView

        model: mullvadFilter

        header: ColumnLayout {
            width: nodeListView.width
            spacing: 0

            KTailctl.DaemonError {}
            KTailctl.OperatorWarning {}
            KTailctl.AuthError {}

            FormCard.FormHeader {
                Layout.fillWidth: true
                title: "Settings"
            }

            FormCard.FormCard {
                Layout.fillWidth: true

                FormCard.FormSwitchDelegate {
                    id: switchTaildropReceiveAutoStart
                    enabled: page.isOperator
                    text: "Auto-start receiver"
                    checked: KTailctl.Config.taildropReceiveAutoStart
                    onCheckedChanged: KTailctl.Config.taildropReceiveAutoStart = switchTaildropReceiveAutoStart.checked
                }

                FolderDialog {
                    id: targetDirectoryDialog
                    title: "Taildrop target directory"
                    parentWindow: page.Window.window
                    onAccepted: KTailctl.Config.taildropReceiveDirectory = KTailctl.Util.urlToPath(targetDirectoryDialog.selectedFolder)
                }

                FormCard.FormButtonDelegate {
                    id: buttonTaildropReceiveDirectory

                    enabled: page.isOperator
                    text: "Target directory: " + KTailctl.Config.taildropReceiveDirectory
                    trailingLogo.source: "fileopen"
                    onClicked: targetDirectoryDialog.open()
                }

                FormCard.FormComboBoxDelegate {
                    id: comboTaildropReceiveConflictStrategy
                    enabled: page.isOperator
                    text: "Conflict strategy"
                    model: ["Skip", "Rename", "Overwrite"]
                    // currentIndex: KTailctl.Tailscale.preferences.netfilterMode
                    // onActivated: KTailctl.Tailscale.preferences.setNetfilterMode(currentIndex)
                }
            }
        }

        delegate: ReceiveJobDelegate {
            id: delegate

            required property string peerId
            required property string hostName
            required property var location

            width: ListView.view.width
            nodeId: peerId
            label: hostName
            sublabel: location ? "(" + location.city + ", " + location.country + ")" : ""
            iconSource: location ? "qrc:/country-flags/country-flag-" + location.countryCode.toLowerCase() : "network-vpn"
        }
    }
}
