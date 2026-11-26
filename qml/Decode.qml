import QtQuick

// Text that decodes: noise characters lock into the real ones left to right, as if read off
// a bad link. `text` is the real text (bind it); play() runs the decode, `delay` ms later.
TypeText {
    id: decode
    property string source
    property real progress: 1
    property int delay: 0
    property int duration: 320
    readonly property string noise: "█▓▒░<>/\\#%&*+=01$@ΞΣΔ"
    text: progress >= 1 ? source : scramble(source, progress, tick)
    property int tick: 0
    function scramble(value, p, _) {
        const locked = Math.floor(value.length * p);
        let out = value.slice(0, locked);
        for (let i = locked; i < value.length; ++i)
            out += value[i] === " " ? " " : noise[Math.floor(Math.random() * noise.length)];
        return out;
    }
    function play() {
        if (!Shell.motion || Theme.quiet || !source.length) { progress = 1; return; }
        run.stop(); progress = 0; run.start();
    }
    SequentialAnimation {
        id: run
        PauseAnimation { duration: decode.delay }
        NumberAnimation { target: decode; property: "progress"; from: 0; to: 1; duration: decode.duration; easing.type: Easing.InQuad }
    }
    Timer { interval: 33; repeat: true; running: run.running; onTriggered: decode.tick++ }
}
