import FieldSignal 1.0
import QtQuick
import QtQuick.Layouts

// A look as a card: a small live sample drawn in the look's own style and colors (a caption,
// a framed row, the accent), its name and what it is for. Tap picks it; hold opens its actions.
Item {
    id: card
    property var look: ({})
    property var c: ({})
    function reload() { Theme.call("", "previewColors", [look.id || ""], v => card.c = v || ({})); }
    onLookChanged: reload()
    Component.onCompleted: reload()
    readonly property bool current: Shell.look === look.id
    signal picked()
    signal menuRequested()
    implicitHeight: sample.height + info.implicitHeight + 24
    Accessible.role: Accessible.Button
    Accessible.name: (look.name || "") + (current ? " · " + Theme.text("lookCurrent") : "")
    Accessible.description: look.hint || ""
    Accessible.onPressAction: card.picked()

    // the frame around the card is the shell's own (the current look)
    PanelFrame {
        anchors.fill: parent
        role: card.current ? "focus" : "panel"
        ink: card.current || tap.pressed ? Theme.accent : Theme.line
        fill: Theme.surface
    }
    // the sample: the look's background, a caption and a selected row in its style
    Rectangle {
        id: sample
        x: 8; y: 8
        width: parent.width - 16
        height: 62
        color: card.c.bg || "#000"
        clip: true
        Image {
            anchors.fill: parent
            visible: !!card.look.wallpaper
            source: card.look.wallpaper ? "file://" + card.look.wallpaper : ""
            sourceSize: Qt.size(160, 80)
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            opacity: 0.35
        }
        Chrome {
            x: 6; y: 6
            width: 62; height: 14
            style: card.c.style || "studio"
            role: "tab"
            weathered: false
            ink: card.c.accent || "#fff"
            fill: card.c.style === "hardline" ? (card.c.accent || "#fff") : (card.c.surface || "#222")
        }
        Chrome {
            x: 72; y: 6
            width: parent.width - 78; height: 14
            style: card.c.style || "studio"
            role: "rule"
            weathered: false
            ink: card.c.accent || "#fff"
        }
        Chrome {
            x: 6; y: 26
            width: parent.width - 12; height: 28
            style: card.c.style || "studio"
            role: "focus"
            weathered: false
            ink: card.c.accent || "#fff"
            fill: card.c.selected || "#444"
            Text {
                x: 12
                anchors.verticalCenter: parent.verticalCenter
                text: "Aa · 12:30"
                color: card.c.onSelected || "#fff"
                font.family: card.c.style === "raster" ? "DejaVu Sans Mono" : card.c.style === "paper" ? "DejaVu Serif" : "DejaVu Sans"
                font.pixelSize: 11
                font.bold: true
            }
            Row {
                anchors.right: parent.right
                anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                spacing: 3
                Repeater {
                    model: ["ink", "muted", "accent", "danger"]
                    Rectangle { required property string modelData; width: 8; height: 8; radius: card.c.style === "studio" ? 4 : 0; color: card.c[modelData] || "#888" }
                }
            }
        }
    }
    ColumnLayout {
        id: info
        x: 10
        y: sample.y + sample.height + 6
        width: parent.width - 20
        spacing: 1
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            TypeText {
                text: card.look.name || ""
                font.family: Theme.display
                font.bold: true
                Layout.fillWidth: true
            }
            // a second sign besides the frame: the current look carries a mark, a changed one a dot
            TypeText {
                visible: card.current || card.look.modified === true
                text: (card.look.modified ? "•" : "") + (card.current ? " ✓" : "")
                color: Theme.accent
                font.family: Theme.mono
            }
        }
        TypeText {
            text: card.look.hint || (card.look.builtin ? "" : Theme.text("lookOwn"))
            color: Theme.muted
            font.pixelSize: Theme.small
            wrapMode: Text.Wrap
            maximumLineCount: 2
            Layout.fillWidth: true
        }
    }
    TapHandler {
        id: tap
        onTapped: card.picked()
        onLongPressed: card.menuRequested()
    }
    TapHandler { acceptedButtons: Qt.RightButton; onTapped: card.menuRequested() }
}
