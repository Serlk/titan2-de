import QtQuick

// An edge of the screen that catches swipes (as Titan's shell gestures): a thin transparent
// strip. Sides, inward: back. Bottom, up: home; up and hold there: tasks; along it: the quick
// switch — to the right the program used before (further: the one before that, a step every
// 90 px), back to the left (Shell.cycleTask).
Window {
    id: edge
    property string side: "left"
    readonly property bool bottom: side === "bottom"
    color: "transparent"
    width: bottom ? 720 : 10
    height: bottom ? 12 : 720
    // the side edges (back) and the bottom (home, recent apps) are switched separately
    readonly property var layout: Panel.state.layout || ({})
    // while the keyboard's strip (suggestions, variations) is up, the bottom is its: its buttons stay
    // where they are and whole, and a swipe up from it goes home itself (titan-keyboard)
    visible: Panel.ready && Panel.online && (bottom ? !Panel.state.keyboardBar && (layout.edgeHome !== undefined ? layout.edgeHome : layout.gestures) !== false
                                                    : (layout.edgeBack !== undefined ? layout.edgeBack : layout.gestures) !== false)

    Item {
        anchors.fill: parent
        DragHandler {
            id: drag
            target: null
            property bool fired: false
            property point still
            property int steps: 0          // quick-switch steps taken in this swipe (signed)
            onActiveChanged: {
                if (active) { fired = false; steps = 0; still = Qt.point(0, 0); hold.stop(); return; }
                hold.stop();
                const t = lastTranslation;
                if (!fired && steps === 0 && edge.bottom && -t.y >= 24 && -t.y > Math.abs(t.x)) { fired = true; Panel.send("home"); }
            }
            property point lastTranslation
            onActiveTranslationChanged: {
                if (!active || fired) return;
                const t = activeTranslation;
                lastTranslation = t;
                if (!edge.bottom) {
                    const inward = edge.side === "left" ? t.x : -t.x;
                    if (inward >= 28 && inward > Math.abs(t.y)) { fired = true; Panel.send("back"); }
                    return;
                }
                // along the edge: the quick switch, a step at 36 px and then every 90 px
                if (steps !== 0 || (Math.abs(t.x) >= 36 && Math.abs(t.x) > 1.5 * Math.abs(t.y))) {
                    hold.stop();
                    const want = Math.sign(t.x) * (1 + Math.floor(Math.max(0, Math.abs(t.x) - 36) / 90));
                    while (steps !== want) {
                        const step = want > steps ? 1 : -1;
                        steps += step;
                        Panel.send(step > 0 ? "next" : "previous");
                    }
                    return;
                }
                // up and holding still: the tasks
                const up = -t.y >= 24 && -t.y > Math.abs(t.x);
                if (Math.abs(t.x - still.x) > 6 || Math.abs(t.y - still.y) > 6) { still = t; if (up) hold.restart(); }
                if (!up) hold.stop();
            }
        }
        Timer { id: hold; interval: 300; onTriggered: if (!drag.fired) { drag.fired = true; Panel.send("tasks"); } }
    }
}
