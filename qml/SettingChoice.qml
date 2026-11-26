import QtQuick
import QtQuick.Controls

ComboBox {
    id: control
    implicitHeight: Theme.touchTarget
    font.family: Theme.mono
    font.pixelSize: Theme.small
    contentItem: TypeText {
        text: control.displayText
        leftPadding: 10
        rightPadding: 28
        font: control.font
    }
    indicator: TypeText {
        x: control.width - 24
        height: control.height
        text: "⌄"
        color: Theme.accent
    }
    background: PanelFrame {
        fill: Theme.surface
        ink: control.activeFocus ? Theme.accent : Theme.line
    }
    delegate: ItemDelegate {
        required property var modelData
        required property int index
        width: control.width
        height: Theme.touchTarget
        contentItem: TypeText {
            text: control.textRole ? modelData[control.textRole] : modelData
            color: control.highlightedIndex === index ? Theme.selectionInk : Theme.ink
        }
        background: Rectangle { color: control.highlightedIndex === index ? Theme.selected : Theme.bg }
    }
    popup.background: PanelFrame { fill: Theme.bg; ink: Theme.accent }
}
