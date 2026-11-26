import QtQuick
import QtQuick.Controls

Slider {
    id: control
    implicitHeight: Theme.touchTarget
    background: Rectangle {
        x: control.leftPadding
        y: control.topPadding + control.availableHeight / 2 - height / 2
        width: control.availableWidth
        height: 3
        color: Theme.line
        Rectangle { width: control.visualPosition * parent.width; height: parent.height; color: Theme.accent }
    }
    handle: Rectangle {
        x: control.leftPadding + control.visualPosition * (control.availableWidth - width)
        y: control.topPadding + control.availableHeight / 2 - height / 2
        width: 18
        height: 28
        color: control.pressed ? Theme.selected : Theme.surface
        border.color: control.enabled ? Theme.accent : Theme.line
        border.width: control.activeFocus ? 2 : 1
    }
}
