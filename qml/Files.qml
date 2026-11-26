import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

FocusScope {
    id: root
    Keys.onDownPressed: list.currentIndex = Math.min(list.count - 1, list.currentIndex + 1)
    Keys.onUpPressed: list.currentIndex = Math.max(0, list.currentIndex - 1)
    Keys.onReturnPressed: Shell.openFile(list.currentIndex)
    Keys.onEnterPressed: Shell.openFile(list.currentIndex)
    ColumnLayout {
        anchors.fill: parent
        spacing: 7
        RowLayout {
            Layout.fillWidth: true
            ControlButton {
                text: "↑"
                onClicked: Shell.parentFolder()
                Accessible.name: Theme.text("parent")
            }
            ControlButton {
                text: "~"
                onClicked: Shell.homeFolder()
                Accessible.name: Theme.text("home")
            }
            TypeText {
                text: Shell.filePath
                Layout.fillWidth: true
                elide: Text.ElideLeft
                font.family: Theme.mono
                font.pixelSize: Theme.small
            }
            ControlButton {
                text: "↻"
                onClicked: Shell.browse(Shell.filePath)
                Accessible.name: Theme.text("refresh")
            }
        }
        ListView {
            id: list
            objectName: "fileList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            model: Shell.files
            clip: true
            reuseItems: true
            currentIndex: 0
            boundsBehavior: Flickable.StopAtBounds
            highlightMoveDuration: Theme.duration
            ScrollBar.vertical: ScrollBar {
                policy: ScrollBar.AsNeeded
            }
            delegate: Item {
                required property var modelData
                required property int index
                width: list.width
                height: 39
                PanelFrame {
                    anchors.fill: parent
                    anchors.bottomMargin: 1
                    visible: list.currentIndex === index
                    role: "focus"
                    fill: Theme.selected
                    ink: Theme.accent
                }
                Glyph {
                    x: 10
                    anchors.verticalCenter: parent.verticalCenter
                    name: modelData.directory ? "files" : "notes"
                    color: list.currentIndex === index ? Theme.selectionInk : Theme.muted
                }
                TypeText {
                    x: 42
                    width: parent.width - 130
                    anchors.verticalCenter: parent.verticalCenter
                    text: modelData.name
                    color: list.currentIndex === index ? Theme.selectionInk : Theme.ink
                    font.pixelSize: Theme.normal
                }
                TypeText {
                    anchors.right: parent.right
                    anchors.rightMargin: 10
                    anchors.verticalCenter: parent.verticalCenter
                    text: modelData.directory ? "/" : modelData.size
                    color: list.currentIndex === index ? Theme.selectionInk : Theme.muted
                    font.family: Theme.mono
                    font.pixelSize: Theme.small
                }
                Accessible.role: Accessible.ListItem
                Accessible.name: modelData.name + (modelData.directory ? " /" : "")
                Accessible.description: modelData.directory ? Theme.text("folder") : (modelData.size || "")
                Accessible.onPressAction: { list.currentIndex = index; Shell.openFile(index); }
                TapHandler {
                    onTapped: {
                        list.currentIndex = index;
                        Shell.openFile(index);
                    }
                }
            }
            TypeText {
                anchors.centerIn: parent
                visible: list.count === 0
                text: Theme.text(Shell.filesLoading ? "loading" : "emptyFolder")
                color: Theme.muted
            }
        }
    }
    Connections {
        target: Shell
        function onFilesChanged() {
            list.currentIndex = 0;
        }
    }
}
