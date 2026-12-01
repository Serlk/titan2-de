import QtQuick
import QtQuick.Controls

// A button of the shell. A press shows at once on any ground (inside a card too — the card's own
// fill was the old press color); a button that cannot be pressed now looks so; working: its
// action runs (a connection taking its time) — a moving mark, and it stays pressable (a second
// press is answered, not swallowed).
Button {
    id: control
    property bool selected: false
    property bool destructive: false
    property bool working: false
    implicitHeight: Math.max(Theme.touchTarget, label.implicitHeight + 16)
    implicitWidth: Math.max(Theme.touchTarget, label.implicitWidth + 20)
    padding: 7
    // a touch leaves no hover behind (a tapped button stayed lit as if still pressed)
    hoverEnabled: !Shell.deviceSession
    focusPolicy: Qt.StrongFocus
    opacity: enabled ? 1 : 0.45
    contentItem: TypeText {
        id: label
        // accessibility: a mark on what is switched on, not only its color
        text: (control.working ? workingMark.frames[workingMark.frame] + " " : "")
              + (control.selected && Shell.stateMarks === true && !control.text.startsWith("✓") ? "✓ " : "") + control.text
        font.pixelSize: Theme.small
        font.family: Theme.mono
        horizontalAlignment: Text.AlignHCenter
        color: control.down ? (control.selected ? Theme.ink : Theme.selectionInk)
             : control.selected ? Theme.selectionInk : control.destructive ? Theme.danger : Theme.ink
    }
    background: PanelFrame {
        role: control.activeFocus || control.selected || control.down ? "focus" : "panel"
        ink: control.destructive ? Theme.danger : control.activeFocus || control.selected || control.hovered || control.down ? Theme.accent : Theme.line
        // pressed: the accent (selected: the plain ground) — never the card's own surface
        fill: control.down ? (control.selected ? Theme.surface : (control.destructive ? Theme.danger : Theme.accent))
            : control.selected ? Theme.selected : control.hovered ? Theme.surface : "transparent"
    }
    Timer {
        id: workingMark
        readonly property var frames: ["◐", "◓", "◑", "◒"]
        property int frame: 0
        interval: 220
        repeat: true
        running: control.working && control.visible
        onTriggered: frame = (frame + 1) % frames.length
    }
}
