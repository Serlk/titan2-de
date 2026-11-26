import QtQuick
import QtQuick.Shapes

// A fingerprint drawn in the look's colors, as Android's enrollment shows it: ridges of a print
// that fill one after another, from the core outward, as the stages pass. While a touch is
// expected the next ridge breathes; a miss shakes the print in the danger color; the end fills
// it all and marks it. Everything follows Theme (palette, motion), nothing is a picture.
Item {
    id: art
    property real progress: 0           // 0…1: the stages passed
    property string mode: "idle"        // idle | waiting | miss | done
    implicitWidth: 180
    implicitHeight: 220
    readonly property int ridges: 11
    readonly property int filled: Math.round(progress * ridges)

    // a miss: a short shake (only with motion), and the danger color for a moment
    function miss() { shake.restart(); missFlash.restart(); }
    property bool flashing: false
    Timer { id: missFlash; interval: 650; onTriggered: art.flashing = false; onRunningChanged: if (running) art.flashing = true }
    SequentialAnimation {
        id: shake
        running: false
        NumberAnimation { target: printItem; property: "x"; to: -8; duration: Shell.motion ? 45 : 0 }
        NumberAnimation { target: printItem; property: "x"; to: 7; duration: Shell.motion ? 70 : 0 }
        NumberAnimation { target: printItem; property: "x"; to: -4; duration: Shell.motion ? 60 : 0 }
        NumberAnimation { target: printItem; property: "x"; to: 0; duration: Shell.motion ? 50 : 0 }
    }
    // the next ridge to fill breathes while a touch is expected
    property real breath: 1
    SequentialAnimation on breath {
        running: art.mode === "waiting" && Shell.motion && art.visible
        loops: Animation.Infinite
        NumberAnimation { from: 1; to: 0.25; duration: 700; easing.type: Easing.InOutSine }
        NumberAnimation { from: 0.25; to: 1; duration: 700; easing.type: Easing.InOutSine }
        onRunningChanged: if (!running) art.breath = 1
    }

    Item {
        id: printItem
        width: art.width
        height: art.height
        Repeater {
            model: art.ridges
            delegate: Shape {
                id: ridge
                required property int index
                anchors.fill: parent
                preferredRendererType: Shape.CurveRenderer
                readonly property bool lit: index < art.filled || art.mode === "done"
                readonly property bool next: index === art.filled && art.mode === "waiting"
                readonly property real r: 9 + index * (Math.min(art.width, art.height * 0.82) / 2 - 12) / (art.ridges - 1)
                // each ridge an open loop; the gap turns from ridge to ridge, as on a real print
                readonly property real gap: 26 + (index % 3) * 14
                readonly property real turn: index % 2 ? 196 : 158
                opacity: next ? art.breath : 1
                ShapePath {
                    strokeColor: art.flashing ? Theme.danger
                               : ridge.lit ? Theme.accent
                               : ridge.next ? Theme.accent
                               : Theme.line
                    strokeWidth: ridge.lit ? 3 : 2
                    fillColor: "transparent"
                    capStyle: Shell.style === "hardline" || Shell.style === "raster" ? ShapePath.SquareCap : ShapePath.RoundCap
                    PathAngleArc {
                        centerX: art.width / 2
                        centerY: art.height / 2 - 8
                        radiusX: ridge.r
                        radiusY: ridge.r * 1.24
                        startAngle: ridge.turn + ridge.gap / 2
                        sweepAngle: 360 - ridge.gap
                    }
                }
            }
        }
        // the mark of a finished print
        Glyph {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            visible: art.mode === "done"
            name: "check"
            color: Theme.accent
        }
    }
}
