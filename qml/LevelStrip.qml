import QtQuick
import QtQuick.Layouts

// A level the finger sets, drawn as the volume keys' readout (Osd.qml): the glyph, VOL / LUX,
// twenty segments with the leading one burning brighter, the value. Drag or tap along the
// segments; ← → step by 5. The value is sent once, when the finger lets go.
FocusScope {
    id: strip
    property string label: "VOL"
    property string glyph: label === "LUX" ? "display" : "audio"
    property int value: 0
    property int from: 0
    property bool muted: false
    property int shown: dragging ? live : value
    property int live: value
    readonly property bool dragging: drag.active || press.pressed
    signal committed(int value)
    implicitHeight: 52
    activeFocusOnTab: true
    Accessible.role: Accessible.Slider
    Accessible.name: label
    Accessible.description: String(shown) + "%"
    Keys.onLeftPressed: commit(Math.max(from, value - 5))
    Keys.onRightPressed: commit(Math.min(100, value + 5))
    function commit(v) { live = v; committed(v); }
    function at(x) {
        const left = segments.mapToItem(strip, 0, 0).x;
        return Math.max(from, Math.min(100, Math.round(((x - left) / segments.width) * 20) * 5));
    }

    PanelFrame { anchors.fill: parent; role: strip.activeFocus ? "focus" : "panel"; ink: strip.dragging || strip.activeFocus ? Theme.accent : Theme.line; fill: Theme.bg }
    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 14
        anchors.rightMargin: 14
        spacing: 10
        Glyph { name: strip.glyph; color: strip.muted ? Theme.muted : Theme.accent }
        TypeText { text: strip.muted ? "MUTE" : strip.label; font.family: Theme.mono; font.weight: Font.Bold; color: Theme.accent; Layout.preferredWidth: 44 }
        Row {
            id: segments
            Layout.fillWidth: true
            Layout.preferredHeight: 18
            spacing: 3
            Repeater {
                model: 20
                delegate: Rectangle {
                    required property int index
                    readonly property bool lit: (index + 1) * 5 <= strip.shown
                    width: (segments.width - 19 * 3) / 20
                    height: segments.height
                    color: lit ? (strip.muted ? Theme.muted : Theme.accent) : "transparent"
                    border.color: lit ? color : Theme.line
                    border.width: 1
                    radius: Shell.style === "studio" ? 2 : 0
                    Rectangle {   // the leading segment burns brighter
                        anchors.fill: parent
                        radius: parent.radius
                        visible: parent.lit && (index + 2) * 5 > strip.shown
                        color: Theme.light ? Theme.ink : "white"
                        opacity: Theme.light ? 0.25 : 0.4
                    }
                }
            }
        }
        TypeText { text: String(strip.shown).padStart(3, "0"); font.family: Theme.mono; color: Theme.ink; Layout.preferredWidth: 40 }
    }
    // the finger: a tap sets the level where it lands, a drag follows it
    TapHandler {
        id: press
        onTapped: point => strip.commit(strip.at(point.position.x))
        onPressedChanged: if (pressed) strip.live = strip.value
    }
    DragHandler {
        id: drag
        target: null
        yAxis.enabled: false
        onCentroidChanged: if (active) strip.live = strip.at(centroid.position.x)
        onActiveChanged: if (!active) strip.commit(strip.live)
    }
}
