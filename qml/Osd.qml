import QtQuick
import QtQuick.Layouts

// The input layer's face: a layer-shell overlay over the whole screen that takes no input
// (main.cpp). What the hardware is doing shows here, whichever window is in front:
// - the level strip: volume keys, and the HUD of titan-gestured (volume, brightness);
// - the ribbon: modes and toasts of the gestures ("мышь", "домой", "скопировано");
// - the mouse badge while the keyboard's sensor is a touchpad;
// - the key map: what each key does here (hold a key, or alt);
// - the radial menu (☰) and the window scrub of the bottom row;
// - the quick switch (Shell.taskSwitch): the recents in a row, the one switched to lit;
// - the charge splash: a charger plugged in (the shell hears it from udev and wakes the screen).
// State comes from titan-gestured over titan-shell.sock (Shell.titan.state).
Window {
    id: hud
    objectName: "osdWindow"
    color: "transparent"
    flags: Qt.WindowTransparentForInput | Qt.FramelessWindowHint
    width: 720
    height: 720
    readonly property var t: Shell.titan.state
    property double now: Date.now()
    readonly property bool mouseOn: t.mouse === true
    readonly property var keys: t.whichkey && (t.whichkey.until === null || t.whichkey.until === undefined || t.whichkey.until * 1000 > now) ? t.whichkey.labels : null
    readonly property var radial: t.radial || null
    readonly property var scrub: t.scrub || null
    visible: switcher.shown || charge.shown || chargeOff.running || strip.shown || stripOff.running || ribbon.shown || mouseOn || keys !== null || radial !== null || scrub !== null
    Timer { interval: 250; repeat: true; running: !!hud.t.whichkey; onTriggered: hud.now = Date.now() }

    // ── level strip ────────────────────────────────────────────────────────
    function level(label, percent, muted) {
        strip.label = label; strip.value = percent; strip.muted = muted;
        stripOff.stop(); crt.yScale = 1; crt.xScale = 1;
        if (!strip.shown) { strip.shown = true; stripSignal.enter(); } else stripSignal.hit();
        linger.restart();
    }
    Connections {
        target: Shell.devices
        function onVolumeShown(percent, isMuted) { hud.level("VOL", percent, isMuted); }
    }
    property var lastHud: null
    property var lastMode: null     // the time of the last mode or toast shown
    onTChanged: {
        // [kind, value, time] / [text, time]: a new time is a new event
        if (t.hud && (!lastHud || t.hud[2] !== lastHud[2])) {
            lastHud = t.hud;
            const kind = String(t.hud[0]).toLowerCase();
            hud.level(kind.startsWith("гром") || kind.startsWith("vol") ? "VOL" : kind.startsWith("ярк") || kind.startsWith("bri") ? "LUX" : String(t.hud[0]).toUpperCase(), Math.round(t.hud[1]), false);
        }
        // the newer of the mode and the toast; a toast stays longer
        const toast = t.toast && t.toast.length >= 2 ? t.toast : null, mode = t.mode && t.mode.length >= 2 ? t.mode : null;
        const isToast = !!toast && (!mode || toast[1] >= mode[1]);
        const latest = isToast ? toast : mode;
        if (latest && latest[1] !== lastMode) {
            lastMode = latest[1];
            ribbon.show(String(latest[0]), isToast ? 3200 : 1400);
        }
    }
    Timer { id: linger; interval: 1600; onTriggered: { strip.shown = false; stripOff.restart(); } }

    Item {
        id: strip
        property bool shown: false
        property string label: "VOL"
        property int value: 0
        property bool muted: false
        visible: shown || stripOff.running
        x: 16
        y: 50
        width: parent.width - 32
        height: 52
        transform: Scale { id: crt; origin.x: strip.width / 2; origin.y: strip.height / 2 }
        SequentialAnimation {
            id: stripOff
            NumberAnimation { target: crt; property: "yScale"; to: 0.02; duration: Shell.motion ? 90 : 0; easing.type: Easing.InQuad }
            NumberAnimation { target: crt; property: "xScale"; to: 0; duration: Shell.motion ? 90 : 0; easing.type: Easing.InExpo }
        }
        Glitch { id: stripSignal; event: true; target: strip; duration: 320 }
        PanelFrame { anchors.fill: parent; role: "panel"; ink: Theme.accent; fill: Theme.bg }
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 14
            anchors.rightMargin: 14
            spacing: 10
            Glyph { name: strip.label === "LUX" ? "display" : "audio"; color: strip.muted ? Theme.muted : Theme.accent }
            TypeText { text: strip.muted ? "MUTE" : strip.label; font.family: Theme.mono; font.weight: Font.Bold; color: Theme.accent; Layout.preferredWidth: 44 }
            Row {
                Layout.fillWidth: true
                Layout.preferredHeight: 18
                spacing: 3
                Repeater {
                    model: 20
                    delegate: Rectangle {
                        required property int index
                        readonly property bool lit: (index + 1) * 5 <= strip.value
                        width: (parent.width - 19 * 3) / 20
                        height: parent.height
                        color: lit ? (strip.muted ? Theme.muted : Theme.accent) : "transparent"
                        border.color: lit ? color : Theme.line
                        border.width: 1
                        Rectangle {   // the leading segment burns brighter
                            anchors.fill: parent
                            visible: parent.lit && (index + 2) * 5 > strip.value
                            color: "white"
                            opacity: 0.4
                        }
                    }
                }
            }
            TypeText { text: String(strip.value).padStart(3, "0"); font.family: Theme.mono; color: Theme.ink; Layout.preferredWidth: 40 }
        }
    }

    // ── ribbon: a mode or a toast, decoded out of noise ─────────────────────
    Item {
        id: ribbon
        property bool shown: false
        function show(text, ms) {
            label.source = text.toUpperCase();
            if (!shown) { shown = true; ribbonSignal.enter(); } else ribbonSignal.hit();
            label.play();
            ribbonLinger.interval = ms;
            ribbonLinger.restart();
        }
        visible: shown
        anchors.horizontalCenter: parent.horizontalCenter
        y: strip.shown ? 110 : 52
        width: Math.min(parent.width - 32, label.implicitWidth + 44)
        height: 34
        Timer { id: ribbonLinger; onTriggered: ribbon.shown = false }
        Glitch { id: ribbonSignal; event: true; target: ribbon; duration: 260 }
        PanelFrame { anchors.fill: parent; role: "rule"; ink: Theme.accent; fill: Qt.rgba(Theme.bg.r, Theme.bg.g, Theme.bg.b, 0.92) }
        Rectangle { x: 8; anchors.verticalCenter: parent.verticalCenter; width: 6; height: 6; color: Theme.accent }
        Decode {
            id: label
            anchors.centerIn: parent
            anchors.horizontalCenterOffset: 6
            duration: 220
            font.family: Theme.mono
            font.weight: Font.Bold
            color: Theme.ink
        }
    }

    // ── the charge splash: the cells fill up to the level, a beam runs through them ──
    Connections {
        target: Shell
        function onChargeStarted(info) { charge.show(info); }
    }
    Item {
        id: charge
        objectName: "chargeSplash"
        property bool shown: false
        property int level: 0
        property bool charging: true
        property bool fast: false
        property int minutes: -1
        readonly property int cells: 10
        readonly property int lit: Math.max(1, Math.ceil(level / 10))
        function show(info) {
            level = Math.max(0, info.level || 0); charging = info.charging !== false;
            fast = info.fast === true; minutes = info.minutesToFull === undefined ? -1 : info.minutesToFull;
            chargeOff.stop(); chargeCrt.yScale = 1; chargeCrt.xScale = 1;
            if (!shown) { shown = true; chargeSignal.enter(); } else chargeSignal.hit();
            chargeTitle.play(); chargeNumber.play();
            fill.restart();
            chargeLinger.restart();
        }
        function duration(m) {
            const h = Math.floor(m / 60), mm = m % 60;
            return h > 0 ? Theme.text("chargeHours").arg(h).arg(mm) : Theme.text("chargeMinutes").arg(mm);
        }
        property real filled: 0          // cells drawn so far (they fill up to the level, then the last one breathes)
        NumberAnimation { id: fill; target: charge; property: "filled"; from: 0; to: charge.lit; duration: Shell.motion ? 520 : 0; easing.type: Easing.OutCubic }
        Timer { id: chargeLinger; interval: 2800; onTriggered: chargeOff.restart() }
        SequentialAnimation {
            id: chargeOff
            NumberAnimation { target: chargeCrt; property: "yScale"; to: 0.02; duration: Shell.motion ? 110 : 0; easing.type: Easing.InQuad }
            NumberAnimation { target: chargeCrt; property: "xScale"; to: 0; duration: Shell.motion ? 110 : 0; easing.type: Easing.InExpo }
            ScriptAction { script: charge.shown = false }
        }
        visible: shown || chargeOff.running
        anchors.fill: parent
        // the screen behind dims a little, as the card comes in
        Rectangle {
            anchors.fill: parent
            color: Theme.bg
            opacity: charge.shown && !chargeOff.running ? 0.55 : 0
            Behavior on opacity { NumberAnimation { duration: Shell.motion ? 180 : 0 } }
        }
        Item {
            id: chargeCard
            anchors.centerIn: parent
            width: Math.min(parent.width - 48, 460)
            height: chargeColumn.implicitHeight + 40
            transform: Scale { id: chargeCrt; origin.x: chargeCard.width / 2; origin.y: chargeCard.height / 2 }
            Glitch { id: chargeSignal; event: true; target: chargeCard; duration: 380 }
            PanelFrame { anchors.fill: parent; role: "focus"; ink: Theme.accent; fill: Theme.bg }
            ColumnLayout {
                id: chargeColumn
                anchors.fill: parent
                anchors.margins: 20
                spacing: 12
                RowLayout {
                    spacing: 10
                    Glyph { name: "charge"; color: Theme.accent }
                    Decode {
                        id: chargeTitle
                        source: Theme.text(charge.charging ? (charge.fast ? "chargeFast" : "chargeOn") : "chargePlugged").toUpperCase()
                        duration: 260
                        font.family: Theme.mono; font.weight: Font.Bold; color: Theme.accent
                        Layout.fillWidth: true
                    }
                }
                // the battery: ten cells and the cap
                RowLayout {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 64
                    spacing: 4
                    Item {
                        id: cellsBox
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Rectangle { anchors.fill: parent; color: "transparent"; border.color: Theme.accent; border.width: 2 }
                        Row {
                            id: cellRow
                            anchors.fill: parent
                            anchors.margins: 6
                            spacing: 4
                            Repeater {
                                model: charge.cells
                                delegate: Rectangle {
                                    id: cell
                                    required property int index
                                    readonly property bool on: index < Math.round(charge.filled)
                                    readonly property bool head: charge.charging && index === charge.lit - 1 && charge.lit < charge.cells + 1
                                    width: (cellRow.width - (charge.cells - 1) * 4) / charge.cells
                                    height: cellRow.height
                                    color: on ? Theme.accent : "transparent"
                                    border.color: on ? Theme.accent : Theme.line
                                    border.width: 1
                                    // the cell being charged breathes
                                    SequentialAnimation on opacity {
                                        running: cell.head && charge.shown && Shell.motion && !fill.running
                                        loops: Animation.Infinite
                                        NumberAnimation { to: 0.25; duration: 420; easing.type: Easing.InOutSine }
                                        NumberAnimation { to: 1; duration: 420; easing.type: Easing.InOutSine }
                                        onRunningChanged: if (!running) cell.opacity = 1
                                    }
                                }
                            }
                        }
                        // the beam: runs along the cells, from empty to the level
                        Rectangle {
                            visible: charge.charging && Shell.motion
                            width: 3
                            height: parent.height - 4
                            y: 2
                            color: "white"
                            opacity: 0.7
                            NumberAnimation on x {
                                running: charge.shown && charge.charging && Shell.motion
                                loops: Animation.Infinite
                                from: 2; to: cellsBox.width - 5
                                duration: 1100
                                easing.type: Easing.InOutQuad
                            }
                        }
                    }
                    Rectangle { Layout.preferredWidth: 8; Layout.preferredHeight: 26; color: Theme.accent }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12
                    Decode {
                        id: chargeNumber
                        source: charge.level + "%"
                        duration: 300
                        font.family: Theme.display; font.pixelSize: Theme.title * 2.4; font.weight: Font.Bold; color: Theme.ink
                    }
                    TypeText {
                        Layout.fillWidth: true
                        Layout.alignment: Qt.AlignBottom
                        horizontalAlignment: Text.AlignRight
                        wrapMode: Text.WordWrap
                        text: !charge.charging ? Theme.text("chargeHeld")
                              : charge.level >= 100 ? Theme.text("chargeFull")
                              : charge.minutes > 0 ? Theme.text("chargeUntilFull").arg(charge.duration(charge.minutes)) : ""
                        font.family: Theme.mono; font.pixelSize: Theme.small; color: Theme.muted
                    }
                }
            }
        }
    }

    // ── the mouse badge ──────────────────────────────────────────────────────
    Item {
        id: badge
        visible: hud.mouseOn
        onVisibleChanged: if (visible) badgeSignal.enter()
        anchors.right: parent.right
        anchors.rightMargin: 16
        y: 52
        width: badgeRow.implicitWidth + 24
        height: 34
        Glitch { id: badgeSignal; event: true; target: badge; duration: 300 }
        PanelFrame { anchors.fill: parent; role: "focus"; ink: Theme.accent; fill: Theme.selected }
        RowLayout {
            id: badgeRow
            anchors.centerIn: parent
            spacing: 8
            Rectangle {
                width: 8; height: 8; radius: 4; color: Theme.selectionInk
                SequentialAnimation on opacity { running: badge.visible && Shell.motion; loops: Animation.Infinite
                    NumberAnimation { to: 0.2; duration: 500 } NumberAnimation { to: 1; duration: 500 } }
            }
            TypeText { text: "MOUSE"; font.family: Theme.mono; font.weight: Font.Bold; color: Theme.selectionInk }
            TypeText { text: "◁ " + Theme.text("hudExit"); font.family: Theme.mono; font.pixelSize: Theme.small; color: Theme.selectionInk }
        }
    }

    // ── the key map: the Titan 2 keyboard with what each key does here ───────
    Item {
        id: keyMap
        objectName: "hudKeyMap"
        readonly property var rows: [
            [["SHIFT", 1], ["SYM", 1], ["BACK", 1], ["HOME", 1], ["MENU", 1], ["ALT", 1]],
            [["Q", 1], ["W", 1], ["E", 1], ["R", 1], ["T", 1], ["Y", 1], ["U", 1], ["I", 1], ["O", 1], ["P", 1]],
            [["A", 1], ["S", 1], ["D", 1], ["F", 1], ["G", 1], ["H", 1], ["J", 1], ["K", 1], ["L", 1], ["BKSP", 1]],
            [["Z", 1], ["X", 1], ["C", 1], ["V", 1], ["SPACE", 2], ["B", 1], ["N", 1], ["M", 1], ["ENTER", 1]]
        ]
        readonly property var caps: ({SHIFT: "⇧", SYM: "sym", BACK: "◁", HOME: "□", MENU: "fn", ALT: "alt", BKSP: "⌫", SPACE: "␣", ENTER: "↵"})
        visible: hud.keys !== null
        onVisibleChanged: if (visible) mapSignal.enter()
        x: 10
        width: parent.width - 20
        height: 4 * 62 + 3 * 4 + 34
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 10
        Glitch { id: mapSignal; event: true; target: keyMap; duration: 420 }
        PanelFrame { anchors.fill: parent; role: "panel"; ink: Theme.accent; fill: Qt.rgba(Theme.bg.r, Theme.bg.g, Theme.bg.b, 0.95) }
        TypeText { x: 12; y: 8; text: "KEYMAP · " + (hud.t.app || "").toUpperCase(); font.family: Theme.mono; font.pixelSize: Theme.small; color: Theme.accent }
        Column {
            x: 8
            y: 30
            width: parent.width - 16
            spacing: 4
            Repeater {
                model: keyMap.rows
                delegate: Row {
                    id: keyRow
                    required property var modelData
                    readonly property int units: modelData.reduce((n, k) => n + k[1], 0)
                    width: parent.width
                    height: 62
                    spacing: 4
                    Repeater {
                        model: keyRow.modelData
                        delegate: Item {
                            required property var modelData
                            readonly property string name: modelData[0]
                            readonly property string action: hud.keys ? (hud.keys[name] || "") : ""
                            width: (keyRow.width - (keyRow.modelData.length - 1) * 4) * modelData[1] / keyRow.units
                            height: keyRow.height
                            opacity: action.length ? 1 : 0.35
                            PanelFrame {
                                anchors.fill: parent
                                role: parent.action.length ? "focus" : "panel"
                                ink: parent.action.length ? Theme.accent : Theme.line
                                fill: parent.action.length ? Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.16) : "transparent"
                            }
                            TypeText {
                                x: 5; y: 3
                                text: keyMap.caps[parent.name] || parent.name
                                font.family: Theme.mono; font.weight: Font.Bold; font.pixelSize: Theme.small
                                color: parent.action.length ? Theme.accent : Theme.muted
                            }
                            TypeText {
                                anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom
                                anchors.margins: 4
                                text: parent.action
                                wrapMode: Text.Wrap
                                maximumLineCount: 2
                                elide: Text.ElideRight
                                font.pixelSize: Theme.small * 0.85
                                lineHeight: 0.9
                                color: Theme.ink
                            }
                        }
                    }
                }
            }
        }
    }

    // ── the radial menu (☰): items on a ring, the selected one lit ────────────
    Item {
        id: ring
        objectName: "hudRadial"
        visible: hud.radial !== null
        onVisibleChanged: if (visible) ringSignal.enter()
        anchors.centerIn: parent
        width: 420
        height: 420
        readonly property var items: hud.radial ? hud.radial.items : []
        readonly property int sel: hud.radial && hud.radial.sel !== null && hud.radial.sel !== undefined ? hud.radial.sel : -1
        // the same slots as titan-gestured: four on the cross, more around from the top
        function angle(i, n) { return n <= 4 ? [270, 0, 90, 180][i] : (270 + i * 360 / n) % 360; }
        Glitch { id: ringSignal; event: true; target: ring; duration: 380 }
        Rectangle {
            anchors.centerIn: parent
            width: 300; height: 300; radius: 150
            color: Qt.rgba(Theme.bg.r, Theme.bg.g, Theme.bg.b, 0.9)
            border.color: Theme.accent
            border.width: 2
            Rectangle { anchors.centerIn: parent; width: 210; height: 210; radius: 105; color: "transparent"; border.color: Theme.line }
            RotationAnimation on rotation { from: 0; to: 360; duration: 24000; loops: Animation.Infinite; running: ring.visible && Shell.motion }
            Repeater {   // tick marks: the ring is an instrument
                model: 48
                delegate: Rectangle {
                    required property int index
                    x: 150 - 1 + Math.cos(index * Math.PI / 24) * 142
                    y: 150 - 4 + Math.sin(index * Math.PI / 24) * 142
                    width: 2; height: index % 4 === 0 ? 8 : 4
                    rotation: index * 7.5 + 90
                    color: Theme.accent
                    opacity: 0.6
                }
            }
        }
        TypeText { anchors.centerIn: parent; text: "☰"; font.pixelSize: Theme.title * 1.6; color: Theme.accent }
        Repeater {
            model: ring.items
            delegate: Item {
                required property var modelData
                required property int index
                readonly property real a: ring.angle(index, ring.items.length) * Math.PI / 180
                readonly property bool lit: index === ring.sel
                width: 128; height: 44
                x: ring.width / 2 + Math.cos(a) * 150 - width / 2
                y: ring.height / 2 + Math.sin(a) * 150 - height / 2
                scale: lit ? 1.12 : 1
                Behavior on scale { enabled: Shell.motion; NumberAnimation { duration: 90; easing.type: Easing.OutExpo } }
                PanelFrame { anchors.fill: parent; role: parent.lit ? "focus" : "panel"; ink: parent.lit ? Theme.accent : Theme.line; fill: parent.lit ? Theme.selected : Theme.surface }
                TypeText {
                    anchors.centerIn: parent
                    width: parent.width - 10
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    text: String(parent.modelData)
                    font.family: Theme.display
                    color: parent.lit ? Theme.selectionInk : Theme.ink
                }
            }
        }
    }

    // ── the scrub of the bottom row: windows of this desk, the one under the finger ──
    Item {
        id: scrubList
        visible: hud.scrub !== null
        onVisibleChanged: if (visible) scrubSignal.enter()
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 24
        width: parent.width - 40
        height: scrubColumn.implicitHeight + 20
        Glitch { id: scrubSignal; event: true; target: scrubList; duration: 300 }
        PanelFrame { anchors.fill: parent; role: "panel"; ink: Theme.accent; fill: Qt.rgba(Theme.bg.r, Theme.bg.g, Theme.bg.b, 0.95) }
        Column {
            id: scrubColumn
            x: 10; y: 10
            width: parent.width - 20
            spacing: 4
            Repeater {
                model: hud.scrub ? hud.scrub.items : []
                delegate: Item {
                    required property var modelData
                    required property int index
                    readonly property bool lit: hud.scrub && index === hud.scrub.idx
                    width: parent.width
                    height: 36
                    PanelFrame { anchors.fill: parent; role: parent.lit ? "focus" : "panel"; ink: parent.lit ? Theme.accent : Theme.line; fill: parent.lit ? Theme.selected : "transparent" }
                    TypeText {
                        x: 10; anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - 20
                        elide: Text.ElideRight
                        text: String(index + 1).padStart(2, "0") + "  " + parent.modelData
                        font.family: Theme.mono
                        color: parent.lit ? Theme.selectionInk : Theme.ink
                    }
                }
            }
        }
    }

    // ── the quick switch: the recents in a row, the program switched to lit ──
    Item {
        id: switcher
        objectName: "taskSwitcher"
        readonly property var state: Shell.taskSwitch || ({})
        readonly property bool shown: state.active === true && (state.items || []).length > 0
        readonly property var items: state.items || []
        readonly property int index: state.index === undefined ? -1 : state.index
        // five at most: the one switched to stays in view
        readonly property int first: Math.max(0, Math.min(index - 2, items.length - 5))
        readonly property var shownItems: items.slice(first, first + 5)
        visible: shown
        onShownChanged: if (shown) switchSignal.enter()
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 28
        width: switchRow.implicitWidth + 20
        height: switchRow.implicitHeight + 20
        Glitch { id: switchSignal; event: true; target: switcher; duration: 280 }
        PanelFrame { anchors.fill: parent; role: "panel"; ink: Theme.accent; fill: Qt.rgba(Theme.bg.r, Theme.bg.g, Theme.bg.b, 0.95) }
        Row {
            id: switchRow
            x: 10; y: 10
            spacing: 6
            Repeater {
                model: switcher.shownItems
                delegate: Item {
                    id: tile
                    required property var modelData
                    required property int index
                    readonly property bool lit: switcher.first + index === switcher.index
                    readonly property var entry: Shell.taskEntry(modelData.id)
                    width: 104; height: 74
                    PanelFrame { anchors.fill: parent; role: tile.lit ? "focus" : "panel"; ink: tile.lit ? Theme.accent : Theme.line; fill: tile.lit ? Theme.selected : "transparent" }
                    AppIcon {
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: 10
                        width: 28; height: 28
                        entry: tile.entry
                        color: tile.lit ? Theme.selectionInk : Theme.ink
                    }
                    TypeText {
                        x: 6; y: 46
                        width: parent.width - 12
                        horizontalAlignment: Text.AlignHCenter
                        text: tile.entry.name || tile.modelData.name
                        font.family: Theme.mono; font.pixelSize: Theme.small
                        color: tile.lit ? Theme.selectionInk : Theme.muted
                    }
                }
            }
        }
    }
}
