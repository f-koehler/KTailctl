pragma ComponentBehavior: Bound

import QtQuick.Controls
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

    readonly property var receiver: KTailctl.Tailscale.taildropReceiver
    readonly property bool isOperator: {
        const op = KTailctl.Tailscale.preferences.operatorUser;
        return op !== "" && op === KTailctl.Util.systemUser();
    }
    readonly property string stateText: {
        switch (page.receiver.state) {
        case KTailctl.TaildropReceiver.Stopped:
            return "Stopped";
        case KTailctl.TaildropReceiver.Starting:
            return "Starting";
        case KTailctl.TaildropReceiver.Waiting:
            return "Waiting for files";
        case KTailctl.TaildropReceiver.Receiving:
            return "Receiving";
        default:
            return page.receiver.running ? "Error, retrying" : "Error";
        }
    }

    ColumnLayout {
        KTailctl.DaemonError {}
        KTailctl.OperatorWarning {}
        KTailctl.AuthError {}

        FormCard.FormHeader {
            title: "Receiver"
        }

        FormCard.FormCard {
            FormCard.FormTextDelegate {
                text: page.stateText
                description: page.receiver.lastError
                textItem.textFormat: Text.PlainText
                descriptionItem.textFormat: Text.PlainText
            }

            FormCard.FormButtonDelegate {
                text: page.receiver.running ? "Stop receiving" : "Start receiving"
                icon.name: page.receiver.running ? "process-stop" : "media-playback-start"
                onClicked: page.receiver.running ? page.receiver.stop() : page.receiver.start()
            }
        }

        FormCard.FormHeader {
            title: "Settings"
        }

        FormCard.FormCard {
            FormCard.FormSwitchDelegate {
                id: switchAutoStart
                enabled: page.isOperator
                text: "Start receiving when KTailctl starts"
                checked: KTailctl.Config.taildropReceiveAutoStart
                onCheckedChanged: KTailctl.Config.taildropReceiveAutoStart = switchAutoStart.checked
            }

            FolderDialog {
                id: targetDirectoryDialog
                title: "Taildrop target directory"
                parentWindow: page.Window.window
                onAccepted: KTailctl.Config.taildropReceiveDirectory = KTailctl.Util.urlToPath(targetDirectoryDialog.selectedFolder)
            }

            FormCard.FormButtonDelegate {
                text: "Target directory"
                enabled: page.isOperator
                description: KTailctl.Config.taildropReceiveDirectory
                trailingLogo.source: "fileopen"
                onClicked: targetDirectoryDialog.open()
            }

            FormCard.FormComboBoxDelegate {
                enabled: page.isOperator
                text: "If a file exists already"
                // The order of the choices in ktailctl_config.kcfg
                model: ["Skip", "Rename", "Overwrite"]
                currentIndex: KTailctl.Config.taildropReceiveConflictStrategy
                onActivated: KTailctl.Config.taildropReceiveConflictStrategy = currentIndex
                description: {
                    switch (currentIndex) {
                    case 0:
                        return "Skip existing files";
                    case 1:
                        return "Append numbers to duplicates";
                    case 2:
                        return "Overwriting existing files";
                    }
                }
            }
        }

        FormCard.FormHeader {
            title: "Transfers"
            visible: transferRepeater.count > 0
        }

        FormCard.FormCard {
            visible: transferRepeater.count > 0

            Repeater {
                id: transferRepeater
                model: page.receiver.jobModel

                delegate: FormCard.AbstractFormDelegate {
                    id: transfer

                    required property var self
                    required property string currentFileName
                    required property double progress
                    required property bool failed
                    required property string errorMessage

                    background: null
                    contentItem: RowLayout {
                        spacing: Kirigami.Units.largeSpacing

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: Kirigami.Units.smallSpacing

                            Label {
                                Layout.fillWidth: true
                                text: transfer.currentFileName
                                textFormat: Text.PlainText
                                elide: Text.ElideMiddle
                            }

                            ProgressBar {
                                visible: !transfer.failed
                                Layout.fillWidth: true
                                value: transfer.progress
                            }

                            Label {
                                visible: transfer.failed
                                Layout.fillWidth: true
                                text: transfer.errorMessage
                                textFormat: Text.PlainText
                                wrapMode: Text.Wrap
                                color: Kirigami.Theme.negativeTextColor
                            }
                        }

                        ToolButton {
                            visible: transfer.failed
                            icon.name: "dialog-close"
                            text: "Dismiss"
                            display: AbstractButton.IconOnly
                            ToolTip.visible: hovered
                            ToolTip.text: text
                            onClicked: transfer.self.dismiss()
                        }
                    }
                }
            }
        }
    }
}
