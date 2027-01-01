import QtQuick
import org.kde.kirigami as Kirigami
import org.fkoehler.KTailctl as KTailctl

// Recent traffic with a peer: upload above the zero line, download below it,
// each with its own scale.
TimeGraph {
    // A KTailctl.PeerStatus instance.
    property var peer: null

    readonly property color uploadColor: Kirigami.Theme.neutralTextColor
    readonly property color downloadColor: Kirigami.Theme.highlightColor
    // Smallest axis maximum, so that keepalives do not look like heavy traffic.
    readonly property real minScale: 1000

    function formatRate(bytesPerSecond: real): string {
        return Qt.locale().formattedDataSize(Math.round(bytesPerSecond), 1, Locale.DataSizeSIFormat) + "/s";
    }

    mirrored: true
    times: peer?.rateTimes ?? []
    series: [
        {
            values: peer?.transmitRates ?? [],
            color: uploadColor,
            down: false
        },
        {
            values: peer?.receiveRates ?? [],
            color: downloadColor,
            down: true
        }
    ]
    intervalMs: Math.max(1000, KTailctl.Config.refreshInterval)
    upMax: Math.max(minScale, ...(peer?.transmitRates ?? []))
    downMax: Math.max(minScale, ...(peer?.receiveRates ?? []))
    formatValue: (value, axisMax, down) => value === 0 ? "0" : (down ? "↓ " : "↑ ") + formatRate(value)

    implicitHeight: Kirigami.Units.gridUnit * 9
}
