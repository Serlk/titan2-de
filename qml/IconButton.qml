import QtQuick
import QtQuick.Controls

Button {
    id: control
    property string glyph: "home"
    property bool selected: false
    implicitWidth: Theme.touchTarget
    implicitHeight: Theme.touchTarget
    padding: 0
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    Accessible.name: text
    ToolTip.visible: hovered
    ToolTip.text: text

    contentItem: Item {
        Glyph {
            anchors.centerIn: parent
            name: control.glyph
            color: control.selected ? Theme.selectionInk : control.hovered ? Theme.accent : Theme.ink
        }
    }

    background: PanelFrame {
        role: control.activeFocus ? "focus" : "panel"
        ink: control.activeFocus || control.selected ? Theme.accent : control.hovered ? Theme.line : "transparent"
        fill: control.selected ? Theme.selected : control.down || control.hovered ? Theme.surface : "transparent"
    }
}
