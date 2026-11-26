import QtQuick
import QtQuick.Effects

// An application's icon in the palette: its file (found in the icon theme when the catalog
// loads) tinted by luminance, so a colourful icon keeps its drawing but reads as part of the
// deck; built-in tools use the shell's own glyphs, as does a program without an icon.
// Software rendering has no shader effects: the icon is shown as it is there.
Item {
    id: root
    property var entry: ({})
    property color color: Theme.ink
    readonly property string path: entry.iconName || ""
    readonly property bool drawn: path.length > 0 && icon.status === Image.Ready
    readonly property bool tinted: GraphicsInfo.api !== GraphicsInfo.Software
    implicitWidth: 28
    implicitHeight: 28

    Glyph {
        anchors.centerIn: parent
        visible: !root.drawn
        name: root.entry.icon || "app"
        color: root.color
    }
    Image {
        id: icon
        anchors.fill: parent
        visible: root.drawn && !root.tinted
        source: root.path.length ? "file://" + root.path : ""
        sourceSize: Qt.size(64, 64)
        fillMode: Image.PreserveAspectFit
        asynchronous: true
        smooth: true
    }
    MultiEffect {
        anchors.fill: parent
        visible: root.drawn && root.tinted
        source: icon
        colorization: 1.0
        colorizationColor: root.color
        brightness: 0.1
        contrast: 0.2
    }
}
