import QtQuick.Controls
import QtQuick.Layouts
import QtQuick
import org.kde.kirigami as Kirigami
import org.fkoehler.KTailctl as KTailctl
import org.kde.kirigamiaddons.formcard as FormCard

FormCard.FormCardPage {
    id: page

    Layout.fillWidth: true

    function closeDetail(): void {
        applicationWindow().pageStack.pop(page);
    }

    Component {
        id: pageLoginProfileInfo

        KTailctl.LoginProfileInfo {}
    }

    KTailctl.DaemonError {}

    KTailctl.OperatorWarning {}

    KTailctl.AuthError {}

    FormCard.FormCard {
        Repeater {
            model: KTailctl.Tailscale.loginProfiles

            delegate: ColumnLayout {
                FormCard.FormTextDelegate {
                    text: self?.name ?? ""
                    leading: Kirigami.Icon {
                        ToolTip.delay: Kirigami.Units.toolTipDelay
                        ToolTip.text: "User avatar"
                        ToolTip.visible: hovered
                        source: self?.userProfile?.profilePicUrl || "user"
                    }
                    trailing: RowLayout {
                        ToolButton {
                            ToolTip.delay: Kirigami.Units.toolTipDelay
                            ToolTip.text: "Switch to this account"
                            ToolTip.visible: hovered
                            icon.name: "system-switch-user"
                            visible: id !== KTailctl.Tailscale.currentLoginProfileId
                            onClicked: KTailctl.Tailscale.switchAccount(id)
                        }
                        ToolButton {
                            ToolTip.delay: Kirigami.Units.toolTipDelay
                            ToolTip.text: "View account information"
                            ToolTip.visible: hovered
                            icon.name: "info"
                            onClicked: {
                                const stack = applicationWindow().pageStack;
                                stack.pop(page);
                                const detail = stack.push(pageLoginProfileInfo.createObject(null, {
                                    loginProfile: KTailctl.Tailscale.loginProfileWithId(id)
                                }));
                                detail.closeRequested.connect(page.closeDetail);
                            }
                        }
                    }
                }

                FormCard.FormDelegateSeparator {
                    visible: index < KTailctl.Tailscale.loginProfiles.rowCount() - 1
                }
            }
        }
    }
}
