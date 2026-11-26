import QtQuick

// Drives a transition on its target: target.layer runs GlitchEffect only while it plays.
//   enter(): the scan beam sweeps down while the torn signal settles
//   hit():   a short burst of corruption, no sweep
// How much of it there is follows the intensity (Shell.intensity) — an effects budget:
//   calm, night ops: a plain fade in, no tearing, no bursts;
//   standard: the full tear is for events (event: true — the shade, the HUD, a call); routine
//             navigation gets the beam with a faint tear;
//   overdrive: everything, harder.
QtObject {
    id: glitch
    property Item target
    property real amount: 0
    property real reveal: 1
    property real time: 0
    property real soft: 0
    readonly property bool running: amount > 0.001 || reveal < 0.999
    property int duration: 420
    property int delay: 0                 // enter(): hidden this long first (staggered arrivals)
    property bool event: false            // a real event: the full tear in the standard budget
    readonly property real strength: Shell.intensity === "overdrive" ? Theme.tearLevel
                                   : Shell.intensity === "standard" ? (event ? 1 : 0.3) : 0

    function enter() {
        if (!Shell.motion) { amount = 0; reveal = 1; return; }
        anim.stop(); burst.stop(); fade.stop();
        if (Theme.quiet) { soft = 1; amount = 0; reveal = 0; fade.start(); return; }
        soft = 0; amount = strength; reveal = 0; anim.start();
    }
    function hit() {
        if (!Shell.motion || Theme.quiet) return;
        anim.stop(); burst.stop(); fade.stop(); soft = 0; reveal = 1; burst.start();
    }

    property SequentialAnimation fade: SequentialAnimation {
        PauseAnimation { duration: glitch.delay * 0.5 }
        NumberAnimation { target: glitch; property: "reveal"; to: 1; duration: Math.min(220, glitch.duration * 0.6); easing.type: Easing.OutCubic }
        ScriptAction { script: glitch.soft = 0 }
    }
    property SequentialAnimation anim: SequentialAnimation {
        PauseAnimation { duration: glitch.delay }
        ParallelAnimation {
            NumberAnimation { target: glitch; property: "reveal"; to: 1; duration: glitch.duration * 0.7; easing.type: Easing.OutCubic }
            SequentialAnimation {
                NumberAnimation { target: glitch; property: "amount"; to: 0.55 * glitch.strength; duration: glitch.duration * 0.25; easing.type: Easing.OutQuad }
                NumberAnimation { target: glitch; property: "amount"; to: 0.85 * glitch.strength; duration: 40 }   // a second jolt
                NumberAnimation { target: glitch; property: "amount"; to: 0; duration: glitch.duration * 0.65; easing.type: Easing.OutExpo }
            }
            NumberAnimation { target: glitch; property: "time"; from: 0; to: glitch.duration / 1000; duration: glitch.duration }
        }
    }
    property SequentialAnimation burst: SequentialAnimation {
        NumberAnimation { target: glitch; property: "amount"; from: 0; to: glitch.strength; duration: 40 }
        NumberAnimation { target: glitch; property: "amount"; to: 0.3 * glitch.strength; duration: 50 }
        NumberAnimation { target: glitch; property: "amount"; to: 0.9 * glitch.strength; duration: 30 }
        NumberAnimation { target: glitch; property: "amount"; to: 0; duration: 180; easing.type: Easing.OutExpo }
    }
    property NumberAnimation clock: NumberAnimation {
        target: glitch; property: "time"; from: 0; to: 0.3; duration: 300; running: glitch.burst.running
    }
    property Component effect: Component {
        GlitchEffect { amount: glitch.amount; reveal: glitch.reveal; time: glitch.time; soft: glitch.soft }
    }
    // the layer (an offscreen copy of the target) exists only while the glitch plays
    onRunningChanged: if (target) target.layer.enabled = running
    onTargetChanged: if (target) target.layer.effect = effect
    Component.onCompleted: if (target) target.layer.effect = effect
}
