import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

FocusScope {
    id: root
    ScrollView {
        anchors.fill: parent
        contentWidth: availableWidth
        clip: true
        ColumnLayout {
            width: root.width - 4
            spacing: 8
            TypeText {
                text: Theme.text("systemHint")
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.muted
                font.pixelSize: Theme.small
            }
            Repeater {
                model: Shell.systemInfo
                delegate: Item {
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.preferredHeight: 41
                    TypeText {
                        text: modelData.label
                        width: 130
                        y: 4
                        color: Theme.muted
                        font.pixelSize: Theme.small
                    }
                    TypeText {
                        text: modelData.value
                        x: 140
                        width: parent.width - 140
                        y: 4
                        font.family: Theme.mono
                        font.pixelSize: Theme.small
                        wrapMode: Text.Wrap
                        maximumLineCount: 2
                    }
                    Rectangle {
                        anchors.bottom: parent.bottom
                        width: parent.width
                        height: 1
                        color: Theme.line
                    }
                }
            }
            ControlButton {
                text: Theme.text("refresh")
                Layout.fillWidth: true
                onClicked: Shell.refreshSystem()
            }
        }
    }
}
