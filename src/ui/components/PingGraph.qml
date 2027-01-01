import QtQuick
import org.kde.kirigami as Kirigami

// Recent ping latencies; failed/timed-out samples render as a faint marker band.
TimeGraph {
    // A KTailctl.Pinger instance (obtained via Tailscale.pinger(address)).
    property var pinger: null

    times: pinger ? pinger.historyTimes : []
    series: pinger ? [
        {
            values: pinger.history,
            color: Kirigami.Theme.highlightColor,
            down: false
        }
    ] : []
    running: pinger?.running ?? false
    intervalMs: pinger ? pinger.intervalMs : 1000
    markFailures: true
    upMax: pinger ? pinger.maxLatencyMs : 0
    formatValue: (value, axisMax) => value.toFixed(axisMax < 10 ? 1 : 0) + " ms"

    implicitHeight: Kirigami.Units.gridUnit * 6
}
