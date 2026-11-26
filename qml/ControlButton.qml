import QtQuick
import QtQuick.Controls

Button {
    id: control
    property bool selected: false
    property bool destructive: false
    implicitHeight: Math.max(Theme.touchTarget, label.implicitHeight + 16)
    implicitWidth: Math.max(Theme.touchTarget, label.implicitWidth + 20)
    padding: 7
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    contentItem: TypeText {
        id: label
        // accessibility: a mark on what is switched on, not only its color
        text: (control.selected && Shell.stateMarks === true && !control.text.startsWith("✓") ? "✓ " : "") + control.text
        font.pixelSize: Theme.small
        font.family: Theme.mono
        horizontalAlignment: Text.AlignHCenter
        color: control.selected ? Theme.selectionInk : control.destructive ? Theme.danger : Theme.ink
    }
    background: PanelFrame {
        role: control.activeFocus || control.selected ? "focus" : "panel"
        ink: control.destructive ? Theme.danger : control.activeFocus || control.selected || control.hovered ? Theme.accent : Theme.line
        fill: control.selected ? Theme.selected : control.down || control.hovered ? Theme.surface : "transparent"
    }
}
