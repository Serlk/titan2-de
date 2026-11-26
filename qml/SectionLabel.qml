import QtQuick

Item {
    id: section

    property string text: ""
    property string detail: ""

    implicitHeight: 20

    PanelFrame {
        width: Math.min(parent.width * 0.7, caption.implicitWidth + 22)
        height: 20
        role: "tab"
        ink: Theme.accent
        fill: Shell.style === "hardline" ? Theme.accent : Theme.surface

        TypeText {
            id: caption

            width: parent.width - 22
            horizontalAlignment: Text.AlignHCenter
            anchors.centerIn: parent
            text: Theme.heading(section.text)
            color: Shell.style === "hardline" ? Theme.bg : Theme.accent
            font.family: Theme.display
            font.pixelSize: Theme.small
            font.weight: Font.Bold
            font.letterSpacing: Theme.headingSpacing
        }

    }

    PanelFrame {
        x: Math.min(parent.width * 0.7, caption.implicitWidth + 22)
        width: Math.max(0, parent.width - x)
        height: 20
        role: "rule"
        ink: Theme.accent
    }

    TypeText {
        anchors.right: parent.right
        anchors.rightMargin: 8
        y: -1
        text: section.detail
        font.family: Theme.mono
        font.pixelSize: 8 * Theme.scale
        color: Theme.muted
    }

}
