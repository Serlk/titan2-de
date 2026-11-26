import QtQuick

// Four bars of one SIM (Modem.SignalQuality): grey when the value is not recent or the radio is
// off; R beside them in roaming; a dash while the level is unknown.
Row {
    id: bars
    property var line: null
    property int level: line ? line.bars : 0
    property bool recent: line ? line.signalRecent : true
    property bool roaming: line ? line.roaming : false
    property real unit: 3
    // effects as information: one bar or none (and the radio on) — the bars hiss like a weak
    // channel. Only while the motion is on and the effects carry information.
    readonly property bool weak: level >= 0 && level <= 1 && recent && Shell.motion && Shell.infoEffects !== false
    property real hiss: 0
    Timer {
        interval: 140
        repeat: true
        running: bars.weak && bars.visible
        onTriggered: bars.hiss = Math.random()
        onRunningChanged: if (!running) bars.hiss = 0
    }
    spacing: 1
    height: 4 * unit + 4
    Repeater {
        model: bars.level >= 0 ? 4 : 0
        delegate: Rectangle {
            required property int index
            width: bars.unit
            height: 4 + index * bars.unit
            anchors.bottom: parent.bottom
            color: index < bars.level ? (bars.recent ? Theme.ink : Theme.muted) : Theme.line
            opacity: bars.weak ? 0.45 + 0.55 * Math.abs(Math.sin((bars.hiss + index * 0.37) * 6.283)) : 1
        }
    }
    Text {
        visible: bars.level < 0
        text: "–"
        color: Theme.muted
        font.family: Theme.mono
        font.pixelSize: Theme.small
        anchors.bottom: parent.bottom
    }
    Text {
        visible: bars.roaming
        text: "R"
        color: Theme.ink
        font.family: Theme.mono
        font.pixelSize: Theme.small * 0.8
        font.bold: true
        anchors.bottom: parent.bottom
    }
}
