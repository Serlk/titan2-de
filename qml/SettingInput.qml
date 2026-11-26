import QtQuick
import QtQuick.Controls

TextField {
    implicitHeight: Theme.touchTarget
    font.family: Theme.mono
    font.pixelSize: Theme.normal
    color: Theme.ink
    placeholderTextColor: Theme.muted
    selectedTextColor: Theme.selectionInk
    selectionColor: Theme.selected
    selectByMouse: true
    padding: 10
    background: PanelFrame {
        fill: Theme.surface
        ink: parent.activeFocus ? Theme.accent : Theme.line
    }
}
