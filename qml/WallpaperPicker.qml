import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Pictures to make the look's wallpaper: Pictures, Downloads and the camera's folder, newest
// first. A tap takes it (the look keeps its own copy, treated in its palette).
FocusScope {
    id: root
    signal chosen()
    property var pictures: []
    Component.onCompleted: Theme.call("", "wallpaperCandidates", [], v => root.pictures = v || [])
    ColumnLayout {
        anchors.fill: parent
        spacing: 8
        TypeText {
            text: root.pictures.length ? Theme.text("wallpaperPick") : Theme.text("wallpaperNone")
            color: Theme.muted
            font.pixelSize: Theme.small
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        GridView {
            id: grid
            objectName: "wallpaperGrid"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            readonly property int perRow: width > 560 ? 4 : 3
            cellWidth: width / perRow
            cellHeight: cellWidth
            model: root.pictures
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            delegate: Item {
                required property var modelData
                required property int index
                width: grid.cellWidth
                height: grid.cellHeight
                Accessible.role: Accessible.Button
                Accessible.name: modelData.name
                Accessible.onPressAction: { Shell.setWallpaper(modelData.path); root.chosen(); }
                Image {
                    anchors.fill: parent
                    anchors.margins: 4
                    source: modelData.url
                    sourceSize: Qt.size(240, 240)
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                    cache: false
                }
                PanelFrame {
                    anchors.fill: parent
                    anchors.margins: 4
                    role: pick.pressed ? "focus" : "panel"
                    ink: pick.pressed ? Theme.accent : Theme.line
                }
                TapHandler { id: pick; onTapped: { Shell.setWallpaper(modelData.path); root.chosen(); } }
            }
        }
    }
}
