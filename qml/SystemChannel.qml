import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// 02 SYSTEM: the phone's state, sampled while this channel is on screen
Item {
    id: root
    property bool shown: false
    readonly property var s: Shell.monitor.state
    Binding { target: Shell.monitor; property: "active"; value: root.shown }

    function size(bytes) { return bytes >= 1073741824 ? (bytes / 1073741824).toFixed(1) + " G" : Math.round(bytes / 1048576) + " M"; }
    function share(used, total) { return total > 0 ? Math.max(0, Math.min(1, used / total)) : 0; }
    function uptime(seconds) {
        const d = Math.floor(seconds / 86400), h = Math.floor(seconds % 86400 / 3600), m = Math.floor(seconds % 3600 / 60);
        return (d ? d + Theme.text("daysShort") + " " : "") + h + ":" + String(m).padStart(2, "0");
    }

    // a labelled reading with a fill bar
    component Meter: ColumnLayout {
        property string label
        property string value
        property real fraction: -1
        property bool hot: false
        spacing: 3
        Layout.fillWidth: true
        RowLayout {
            Layout.fillWidth: true
            TypeText { text: label; color: Theme.muted; font.family: Theme.mono; font.pixelSize: Theme.small; Layout.fillWidth: true }
            TypeText { text: value; color: hot ? Theme.danger : Theme.ink; font.family: Theme.mono; font.pixelSize: Theme.normal }
        }
        PanelFrame {
            visible: fraction >= 0
            Layout.fillWidth: true
            Layout.preferredHeight: 8
            role: "rule"
            ink: Theme.line
            fill: "transparent"
            Rectangle {
                width: parent.width * Math.max(0, fraction)
                height: parent.height
                color: hot ? Theme.danger : Theme.accent
            }
        }
    }

    ScrollView {
        id: scroll
        anchors.fill: parent
        contentWidth: availableWidth
        clip: true
        GridLayout {
            width: scroll.availableWidth
            columns: width > 520 ? 2 : 1
            columnSpacing: 10
            rowSpacing: 10

            HomeModule {
                title: Theme.text("cpu")
                detail: (root.s.cores || "—") + " ×"
                Layout.fillWidth: true
                Layout.preferredHeight: 104
                ColumnLayout {
                    anchors.fill: parent
                    Meter { label: Theme.text("load"); value: (root.s.cpu ?? "—") + "%"; fraction: (root.s.cpu ?? 0) / 100; hot: (root.s.cpu ?? 0) > 85 }
                    TypeText { text: Theme.text("loadAverage") + "  " + (root.s.load || "—"); color: Theme.muted; font.family: Theme.mono; font.pixelSize: Theme.small }
                }
            }
            HomeModule {
                title: Theme.text("memory")
                detail: root.s.ramTotal ? root.size(root.s.ramTotal) : ""
                Layout.fillWidth: true
                Layout.preferredHeight: 104
                ColumnLayout {
                    anchors.fill: parent
                    Meter { label: "RAM"; value: root.s.ramTotal ? root.size(root.s.ramUsed) + " / " + root.size(root.s.ramTotal) : "—"; fraction: root.share(root.s.ramUsed, root.s.ramTotal) }
                    Meter { visible: !!root.s.swapTotal; label: "SWAP"; value: root.s.swapTotal ? root.size(root.s.swapUsed) : ""; fraction: root.share(root.s.swapUsed, root.s.swapTotal) }
                }
            }
            HomeModule {
                title: Theme.text("battery")
                detail: root.s.battery ? root.s.battery.capacity + "%" : "AC"
                Layout.fillWidth: true
                Layout.preferredHeight: 104
                ColumnLayout {
                    anchors.fill: parent
                    Meter {
                        label: root.s.battery ? root.s.battery.status : Theme.text("noBattery")
                        value: root.s.battery ? root.s.battery.capacity + "%" : "—"
                        fraction: root.s.battery ? root.s.battery.capacity / 100 : -1
                        hot: !!root.s.battery && root.s.battery.capacity <= 15
                    }
                    TypeText {
                        visible: !!root.s.battery
                        text: root.s.battery ? [root.s.battery.celsius !== undefined ? root.s.battery.celsius.toFixed(1) + " °C" : "",
                                                root.s.battery.volts !== undefined ? root.s.battery.volts.toFixed(2) + " V" : "",
                                                root.s.battery.amps !== undefined ? (root.s.battery.amps * 1000).toFixed(0) + " mA" : "",
                                                root.s.battery.health || ""].filter(t => t).join("  ·  ") : ""
                        color: Theme.muted; font.family: Theme.mono; font.pixelSize: Theme.small
                    }
                }
            }
            HomeModule {
                title: Theme.text("temperature")
                Layout.fillWidth: true
                Layout.preferredHeight: 104
                Column {
                    anchors.fill: parent
                    spacing: 2
                    Repeater {
                        model: root.s.temps || []
                        delegate: RowLayout {
                            required property var modelData
                            width: parent.width
                            TypeText { text: modelData.name; color: Theme.muted; font.family: Theme.mono; font.pixelSize: Theme.small; Layout.fillWidth: true; elide: Text.ElideRight }
                            TypeText { text: modelData.celsius.toFixed(1) + " °C"; color: modelData.celsius >= 70 ? Theme.danger : Theme.ink; font.family: Theme.mono }
                        }
                    }
                }
            }
            HomeModule {
                title: Theme.text("storage")
                Layout.fillWidth: true
                Layout.preferredHeight: 84
                Meter {
                    anchors.fill: parent
                    label: "/"
                    value: root.s.diskTotal ? root.size(root.s.diskUsed) + " / " + root.size(root.s.diskTotal) : "—"
                    fraction: root.share(root.s.diskUsed, root.s.diskTotal)
                    hot: root.share(root.s.diskUsed, root.s.diskTotal) > 0.92
                }
            }
            HomeModule {
                title: Theme.text("uptime")
                detail: Shell.signalStatus.technology || ""
                Layout.fillWidth: true
                Layout.preferredHeight: 84
                ColumnLayout {
                    anchors.fill: parent
                    TypeText { text: root.s.uptime ? root.uptime(root.s.uptime) : "—"; font.family: Theme.mono; font.pixelSize: Theme.title }
                    TypeText {
                        text: Shell.modem.available ? Shell.modem.lines.filter(l => l.present).map(l => l.tag + " " + (l.registered ? l.label + " " + l.signal + "%" : Theme.text("sim_" + l.indicator))).join(" · ") : Theme.text("noModem")
                        color: Theme.muted; font.family: Theme.mono; font.pixelSize: Theme.small
                    }
                }
            }
        }
    }
}
