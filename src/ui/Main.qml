import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQml
import org.kde.kirigami as Kirigami
import org.fkoehler.KTailctl as KTailctl

Kirigami.ApplicationWindow {
    id: root

    readonly property bool isOperator: {
        const op = KTailctl.Tailscale.preferences.operatorUser;
        return op !== "" && op === KTailctl.Util.systemUser();
    }

    globalDrawer: Kirigami.GlobalDrawer {
        id: globalDrawer

        collapsed: true
        collapsible: true
        modal: false
        title: "KTailctl"
        titleIcon: ":/icons/logo.svg"

        actions: [
            Kirigami.PagePoolAction {
                icon.name: "system-users"
                page: Qt.resolvedUrl("LoginProfileList.qml")
                pagePool: mainPagePool
                text: i18n("Login Profiles")
            },
            Kirigami.PagePoolAction {
                icon.name: "distribute-graph-directed"
                page: Qt.resolvedUrl("PeerList.qml")
                pagePool: mainPagePool
                text: i18n("Peers")
            },
            Kirigami.PagePoolAction {
                icon.name: "globe"
                page: Qt.resolvedUrl("ExitNodeList.qml")
                pagePool: mainPagePool
                text: i18n("Exit Nodes")
            },
            Kirigami.PagePoolAction {
                icon.name: "download"
                page: Qt.resolvedUrl("TaildropReceive.qml")
                pagePool: mainPagePool
                text: i18n("Taildrop Receive")
            },
            Kirigami.PagePoolAction {
                icon.name: "settings-configure"
                page: Qt.resolvedUrl("Settings.qml")
                pagePool: mainPagePool
                text: i18n("Settings")
            },
            Kirigami.PagePoolAction {
                icon.name: "help-about"
                page: Qt.resolvedUrl("About.qml")
                pagePool: mainPagePool
                text: i18n("About")
            },
            Kirigami.Action {
                visible: root.isOperator
                icon.name: ((KTailctl.Tailscale.status.backendState == KTailctl.Status.Starting) || (KTailctl.Tailscale.status.backendState == KTailctl.Status.Running)) ? "process-stop" : "media-playback-start"
                text: ((KTailctl.Tailscale.status.backendState == KTailctl.Status.Starting) || (KTailctl.Tailscale.status.backendState == KTailctl.Status.Running)) ? "Stop Tailscale" : "Start Tailscale"
                onTriggered: KTailctl.Tailscale.toggle()
            },
            Kirigami.Action {
                icon.name: "application-exit"
                text: i18n("Quit")

                onTriggered: Qt.quit()
            }
        ]
    }

    Kirigami.PagePool {
        id: mainPagePool
    }

    Component.onCompleted: {
        mainPagePool.loadPage(Qt.resolvedUrl("LoginProfileList.qml"));
        mainPagePool.loadPage(Qt.resolvedUrl("PeerList.qml"));
        mainPagePool.loadPage(Qt.resolvedUrl("ExitNodeList.qml"));
        mainPagePool.loadPage(Qt.resolvedUrl("Settings.qml"));
        mainPagePool.loadPage(Qt.resolvedUrl("About.qml"));
        pageStack.push(mainPagePool.loadPage(Qt.resolvedUrl("PeerList.qml")));
    }
}
