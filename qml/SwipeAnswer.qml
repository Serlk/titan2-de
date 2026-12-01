import QtQuick

// One slider for a ringing call: the knob follows the finger — to the left it answers, to the
// right it declines, past 60 % of the way; let go short of that, it springs back. Its trail is
// the shell's glitch: two torn copies of the knob behind it, by how far it went (none in the
// quiet intensities). The sides are buttons too for a screen reader.
Item {
    id: swipe
    property color tint: Theme.accent
    signal answered()
    signal declined()
    implicitHeight: Math.max(Theme.touchTarget * 1.6, 72)
    property real offset: 0
    readonly property real reach: Math.max(1, width / 2 - knob.width / 2 - 6)
    readonly property real progress: Math.min(1, Math.abs(offset) / reach)
    readonly property bool toAnswer: offset < 0
    readonly property color sideColor: toAnswer ? tint : Theme.danger

    function release() {
        if (offset <= -reach * 0.6) { offset = -reach; answered(); }
        else if (offset >= reach * 0.6) { offset = reach; declined(); }
        offset = 0;
    }
    Behavior on offset {
        enabled: !drag.active
        NumberAnimation { duration: Shell.motion ? 220 : 0; easing.type: Easing.OutBack }
    }

    PanelFrame {
        anchors.fill: parent
        role: "panel"
        fill: Theme.surface
        ink: swipe.progress > 0.05 ? swipe.sideColor : Theme.line
    }
    // the two ends: what each side does, brighter as the knob comes
    TypeText {
        objectName: "swipeAnswerSide"
        anchors.left: parent.left
        anchors.leftMargin: 14
        anchors.verticalCenter: parent.verticalCenter
        text: "◂ " + Theme.text("answer")
        color: swipe.tint
        font.family: Theme.mono
        font.bold: true
        opacity: 0.55 + (swipe.toAnswer ? swipe.progress * 0.45 : -swipe.progress * 0.4)
        Accessible.role: Accessible.Button
        Accessible.name: Theme.text("answer")
        Accessible.onPressAction: swipe.answered()
    }
    TypeText {
        objectName: "swipeDeclineSide"
        anchors.right: parent.right
        anchors.rightMargin: 14
        anchors.verticalCenter: parent.verticalCenter
        text: Theme.text("decline") + " ▸"
        color: Theme.danger
        font.family: Theme.mono
        font.bold: true
        opacity: 0.55 + (!swipe.toAnswer ? swipe.progress * 0.45 : -swipe.progress * 0.4)
        Accessible.role: Accessible.Button
        Accessible.name: Theme.text("decline")
        Accessible.onPressAction: swipe.declined()
    }
    // the glitch trail
    Repeater {
        model: Theme.quiet ? 0 : 2
        delegate: PanelFrame {
            required property int index
            width: knob.width
            height: knob.height * (index === 0 ? 0.42 : 0.3)
            x: knob.x - swipe.offset * 0.22 * (index + 1) + (index === 0 ? 3 : -4)
            y: knob.y + (index === 0 ? knob.height * 0.12 : knob.height * 0.62)
            role: "panel"
            fill: swipe.sideColor
            ink: swipe.sideColor
            opacity: swipe.progress * (index === 0 ? 0.35 : 0.22)
            visible: swipe.progress > 0.03
        }
    }
    PanelFrame {
        id: knob
        objectName: "swipeKnob"
        width: Math.max(swipe.height * 1.25, 84)
        height: swipe.height - 12
        x: (swipe.width - width) / 2 + swipe.offset
        y: 6
        role: "focus"
        ink: swipe.progress > 0.05 ? swipe.sideColor : swipe.tint
        fill: swipe.progress > 0.05 ? swipe.sideColor : Theme.bg
        Glyph {
            anchors.centerIn: parent
            name: "phone"
            color: swipe.progress > 0.05 ? Theme.selectionInk : swipe.tint
            rotation: swipe.offset > 0 ? 135 * swipe.progress : 0
        }
    }
    DragHandler {
        id: drag
        target: null
        xAxis.enabled: true
        yAxis.enabled: false
        onTranslationChanged: swipe.offset = Math.max(-swipe.reach, Math.min(swipe.reach, translation.x))
        onActiveChanged: if (!active) swipe.release()
    }
    // the nudge at rest, so it reads as something to move
    SequentialAnimation {
        running: !drag.active && Shell.motion && !Theme.quiet && swipe.visible
        loops: Animation.Infinite
        PauseAnimation { duration: 1600 }
        NumberAnimation { target: swipe; property: "offset"; to: -10; duration: 160; easing.type: Easing.OutQuad }
        NumberAnimation { target: swipe; property: "offset"; to: 10; duration: 220; easing.type: Easing.InOutQuad }
        NumberAnimation { target: swipe; property: "offset"; to: 0; duration: 160; easing.type: Easing.InQuad }
    }
}
