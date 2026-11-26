import QtQuick

// A SIM's mark: its number in its color ("1" / "2"; the model's initial for another modem),
// filled when chosen. line: a Shell.modem line, or set slot / color / tag directly.
Rectangle {
    id: badge
    property var line: null
    property int slot: line ? line.slot : 0
    property string tint: line ? line.color : ""
    property string tag: line ? line.tag : ""
    property bool filled: false
    property bool dim: false
    property bool inverse: false              // on a selected (accent) row
    readonly property color ink: inverse ? Theme.selectionInk : dim ? Theme.muted : Theme.simColor(tint)
    visible: slot > 0
    implicitWidth: Math.max(implicitHeight, label.implicitWidth + 6)
    implicitHeight: Math.round(Theme.small * 1.45)
    color: filled ? ink : "transparent"
    border.color: ink
    border.width: 1
    radius: 1
    Accessible.name: tag || ("SIM " + slot)
    Text {
        id: label
        anchors.centerIn: parent
        text: badge.slot <= 2 ? String(badge.slot) : (badge.tag || "?").charAt(0).toUpperCase()
        color: badge.filled ? Theme.bg : badge.ink
        font.family: Theme.mono
        font.pixelSize: Theme.small * 0.9
        font.bold: true
    }
}
