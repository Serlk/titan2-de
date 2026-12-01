import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtCore

// The pull-down shade: a layer-shell overlay over everything (main.cpp), as on Android in two
// stages. The first pull shows a row of quick tiles, what is playing and the notifications;
// pulling the shade further (or the chevron) opens every tile with labels. It follows the
// finger: up collapses or puts it away, down expands. Tap outside or ◁ closes it. Tiles: tap
// toggles; hold one (or the pencil) to edit the set as on Android — − / + take tiles out and
// put them back, dragging a tile moves it. Brightness is automatic, volume is on the keys.
//
// Motion: the sheet is acquired by a scan beam (Glitch), the tiles lock in one after another,
// labels decode out of noise; closing switches it off like a CRT, a swipe tears it away.
// With motion off everything is instant.
Window {
    id: shade
    objectName: "shadeWindow"
    color: "transparent"
    visible: Shell.shadeOpen || crtOff.running || swipeAway.running
    property bool expanded: false
    property bool editing: false
    property bool swiped: false            // the close came from a swipe: tear away, no CRT
    property real pull: 0                  // the finger's travel while dragging the sheet
    property int peek: -1                  // the notification picked by keys and the sensor (titan-gestured)
    signal arrive(bool all)                // tiles and labels play their entrance

    readonly property var devices: Shell.devices
    readonly property var net: devices.data.network || ({})
    readonly property var bt: (devices.data.bluetooth && devices.data.bluetooth.adapters || [])[0]
    readonly property var keyLight: Shell.keyLight
    readonly property var media: Shell.media || ({})

    readonly property var hw: Shell.hardware
    readonly property var power: devices.data.power || ({})
    readonly property var allTiles: ["wifi", "bluetooth", "data", "airplane", "dnd", "ringer", "torch", "rotate", "hotspot",
                                     "location", "saver", "record", "intensity", "nightops", "autobright", "keylight",
                                     "capture", "lock", "power", "settings"]
    Settings { id: saved; category: "shade"; property string tiles: ""; property string beforeNight: "standard"; property bool sliders: true
               property bool brightnessStrip: true; property bool volumeStrip: true; property bool stripsMigrated: false }
    // the strips as Settings → Gestures left them: read again on every pull (that page writes the
    // file through its own Settings object, or from the settings program — this one would keep
    // the values it had at the start)
    property bool brightnessStrip: saved.brightnessStrip
    property bool volumeStrip: saved.volumeStrip
    function readStrips() {
        saved.sync();
        brightnessStrip = String(saved.value("brightnessStrip", true)) !== "false";
        volumeStrip = String(saved.value("volumeStrip", true)) !== "false";
    }
    // the single switch of the first version becomes the two (once)
    Component.onCompleted: if (!saved.stripsMigrated) {
        if (!saved.sliders) { saved.brightnessStrip = false; saved.volumeStrip = false; }
        saved.stripsMigrated = true;
    }
    readonly property var activeTiles: {
        const list = saved.tiles.length ? saved.tiles.split(",").filter(t => allTiles.includes(t)) : [];
        return list.length ? list : ["wifi", "bluetooth", "data", "torch", "dnd", "ringer", "airplane", "rotate", "hotspot",
                                     "location", "saver", "record", "intensity", "nightops", "autobright", "keylight",
                                     "capture", "lock", "power", "settings"];
    }
    readonly property var backlight: ((devices.data.display && devices.data.display.backlights) || [])[0]
    readonly property var sink: ((devices.data.audio && devices.data.audio.sinks) || []).find(s => s.default) || null
    readonly property var shownTiles: editing ? activeTiles.concat(allTiles.filter(t => !activeTiles.includes(t))) : activeTiles
    readonly property int compactCount: 6

    function close() { Shell.shadeOpen = false; }
    // notifications grouped by application: the newest of each app shows, the rest unfold
    property var openGroups: ({})
    function groupCount(app) { return Shell.notifications.history.filter(n => n.app === app).length; }
    function firstOfGroup(index) {
        const list = Shell.notifications.history;
        return list.findIndex(n => n.app === list[index].app) === index;
    }
    // the finger let go of the sheet after travelling d (negative: up)
    function release(d) {
        if (d < -70 && !(expanded && d > -200)) {
            // torn off from where the finger left it
            sheet.y += pull; pull = 0;
            swiped = true; close();
            return;
        }
        settle.restart();
        if (d < -70) setExpanded(false);
        else if (d > 60 && !expanded) setExpanded(true);
    }
    function setExpanded(on) {
        if (expanded === on) return;
        body.contentY = 0;
        expanded = on;
        if (!on) editing = false;
        tear.hit();
        arrive(on);
    }
    function startEditing() {
        if (editing) return;
        if (!expanded) setExpanded(true);
        else { tear.hit(); arrive(true); }
        editing = true;
    }
    // a tile dragged in the editor and let go at point (in the grid): before the tile it was
    // dropped on; dropped among the hidden ones, it is taken out
    function dropTile(id, point, dragged) {
        let over = null;
        for (let i = 0; i < tiles.count; ++i) {
            const it = tiles.itemAt(i);
            if (!it || it === dragged || !it.visible) continue;
            if (point.x >= it.x && point.x <= it.x + it.width && point.y >= it.y && point.y <= it.y + it.height) { over = it; break; }
        }
        if (!over) return;
        let list = activeTiles.slice();
        const from = list.indexOf(id);
        if (list.includes(over.modelData)) {
            if (from >= 0) list.splice(from, 1);
            list.splice(list.indexOf(over.modelData), 0, id);
        } else if (from >= 0 && list.length > 1) list.splice(from, 1);
        saved.tiles = list.join(",");
    }
    function toggleEdit(id) {
        let list = activeTiles.slice();
        if (list.includes(id)) { if (list.length > 1) list.splice(list.indexOf(id), 1); }
        else list.push(id);
        saved.tiles = list.join(",");
    }
    function tile(id) {
        // the phone: airplane mode is both modems LOW (ModemManager), not the WWAN radio
        const phone = Shell.phoneEnabled && Shell.modem.available;
        const radiosOff = phone ? Shell.modem.airplane : net.wifiEnabled !== true && net.mobileEnabled !== true && !(bt && bt.powered);
        const data = net.mobileData || ({});
        switch (id) {
        case "wifi": {
            // connected: the network's name instead of ON
            const joined = (net.networks || []).find(n => n.active === true);
            return {glyph: "wifi", label: "Wi-Fi", on: net.wifiEnabled === true, available: net.wifiHardware !== false, section: "network",
                    state: net.wifiEnabled === true && joined ? joined.ssid : ""};
        }
        case "bluetooth": return {glyph: "bluetooth", label: "Bluetooth", on: !!bt && bt.powered === true, available: !!bt, section: "bluetooth"};
        case "data": return {glyph: "sim", label: Theme.text("mobileData"),
                             state: Shell.signalStatus.dataStalled ? Theme.text("retry").toUpperCase() : "",
                             on: data.active === true, available: !!data.uuid && !Shell.modem.airplane, section: "mobile"};
        case "airplane": return {glyph: "airplane", label: Theme.text("shadeAirplane"), on: radiosOff, available: true, section: "network"};
        case "dnd": return {glyph: "moon", label: Theme.text("doNotDisturb"), on: Shell.notifications.quiet, available: true, section: "notifications"};
        case "ringer": return {glyph: "audio", label: Theme.text("ringerTile"), state: Theme.text("ringer_" + Shell.notifications.ringer).toUpperCase(),
                               on: Shell.notifications.ringer !== "sound", available: true, section: "notifications"};
        case "intensity": return {glyph: "controls", label: Theme.text("intensity"),
                                   state: Theme.text("intensity_" + (Shell.intensity === "nightops" ? "standard" : Shell.intensity)).toUpperCase(),
                                   on: Shell.intensity === "overdrive", available: Shell.intensity !== "nightops", section: "appearance"};
        case "nightops": return {glyph: "night", label: Theme.text("intensity_nightops"), on: Shell.intensity === "nightops",
                                 available: true, section: "appearance"};
        case "autobright": return {glyph: "display", label: Theme.text("shadeAutoBright"), on: Shell.powerManager.autoBrightness === true,
                                    available: Shell.powerManager.autoBrightnessAvailable === true, section: "display"};
        case "keylight": return {glyph: "backlight", label: Theme.text("shadeKeyLight"), on: !!keyLight && keyLight.on, available: !!keyLight && keyLight.available, section: "keyboard"};
        case "torch": return {glyph: "torch", label: Theme.text("shadeTorch"), on: hw.torch, available: hw.torchAvailable};
        case "rotate": return {glyph: "rotate", label: Theme.text("shadeRotate"), state: Theme.text(hw.autoRotate ? "rotateAuto" : "rotateLocked").toUpperCase(),
                               on: hw.autoRotate, available: hw.rotationAvailable, section: "display"};
        case "hotspot": {
            // on, starting (or bringing its VPN up), with the VPN mode and the devices connected
            const h = Shell.hotspot;
            const st = h.state === "on" ? (h.vpn.length ? "VPN" + (h.clients > 0 ? " · " + h.clients : "") : (h.clients > 0 ? String(h.clients) : ""))
                     : h.state === "off" ? (h.vpn.length ? "VPN" : "") : "…";
            return {glyph: "hotspot", label: Theme.text("shadeHotspot"), state: st, on: h.state !== "off" && h.state !== "stopping",
                    available: h.available, section: "hotspot"};
        }
        case "location": return {glyph: "location", label: Theme.text("shadeLocation"), on: Shell.location.enabled,
                                 available: Shell.location.available || Shell.location.enabled, section: "location"};
        case "saver": return {glyph: "saver", label: Theme.text("shadeSaver"), on: power.activeProfile === "power-saver",
                              available: (power.profiles || []).includes("power-saver"), section: "power"};
        case "record": return {glyph: "record", label: Theme.text(hw.recording ? "shadeRecording" : "shadeRecord"), on: hw.recording,
                               available: hw.recorderAvailable || hw.recording};
        case "capture": return {glyph: "capture", label: Theme.text("shadeCapture"), action: true, available: true};
        case "lock": return {glyph: "lock", label: Theme.text("shadeLock"), action: true, available: true, section: "power"};
        case "power": return {glyph: "power", label: Theme.text("shadePower"), action: true, available: true, section: "power"};
        default: return {glyph: "settings", label: Theme.text("settings"), action: true, available: true};
        }
    }
    function activate(id, state) {
        switch (id) {
        case "wifi": devices.perform("wifiPower", {enabled: !state.on}); break;
        case "bluetooth": devices.perform("bluetoothPower", {id: bt.path, enabled: !state.on}); break;
        case "data":
            if (Shell.signalStatus.dataStalled) Shell.retryData();
            else devices.perform("mobileData", {enabled: !state.on});
            break;
        case "airplane":
            devices.perform("wifiPower", {enabled: state.on});
            if (Shell.phoneEnabled && Shell.modem.available) Shell.modem.setAirplane(!state.on);
            else devices.perform("mobilePower", {enabled: state.on});
            if (bt && !state.on) devices.perform("bluetoothPower", {id: bt.path, enabled: false});
            break;
        case "dnd": Shell.notifications.quiet = !Shell.notifications.quiet; break;
        case "ringer": {
            const order = ["sound", "vibrate", "silent"];
            Shell.notifications.setPreference("ringer", order[(order.indexOf(Shell.notifications.ringer) + 1) % 3]);
            break;
        }
        case "autobright": Shell.powerManager.setAutoBrightness(!state.on); break;
        case "intensity": {
            const order = ["calm", "standard", "overdrive"];
            Shell.intensity = order[(order.indexOf(Shell.intensity) + 1) % 3];
            break;
        }
        case "nightops":
            if (Shell.intensity === "nightops") Shell.intensity = saved.beforeNight || "standard";
            else { saved.beforeNight = Shell.intensity; Shell.intensity = "nightops"; }
            break;
        case "keylight": keyLight.toggle(); break;   // "never" ↔ the last timeout (titan-gestured applies it)
        case "torch": hw.setTorch(!state.on); break;
        case "rotate": hw.setAutoRotate(!state.on); break;
        case "hotspot": Shell.hotspot.toggle(); break;    // the first time it makes a profile (settings: hold)
        case "location": Shell.location.setEnabled(!state.on); break;
        case "saver": devices.perform("powerProfile", {id: state.on ? "balanced" : "power-saver"}); break;
        case "record":
            if (state.on) hw.setRecording(false);
            else { close(); recordLater.restart(); }      // the shade must not be in the first frames
            break;
        case "capture": close(); captureLater.restart(); break;      // the shade must be gone from the picture
        case "lock": close(); devices.perform("lock"); break;
        case "power": close(); Shell.presentPage(Shell.page); Shell.powerManager.openMenu(); break;
        default: close(); Shell.presentPage("settings"); break;
        }
    }
    Timer { id: captureLater; interval: 450; onTriggered: shade.devices.perform("screenshot") }
    Timer { id: recordLater; interval: 450; onTriggered: shade.hw.setRecording(true) }

    // titan-gestured's "peek" of notifications is this shade: ☰ / hold N / the top edge open it,
    // a swipe picks, ↵ opens, ⌫ / D dismisses, ☰ clears, ◁ closes
    Connections {
        target: Shell.titan
        function onCommand(name, args) {
            const list = Shell.notifications.history;
            const picked = shade.peek >= 0 && shade.peek < list.length ? list[shade.peek] : null;
            switch (name) {
            case "peek_open": Shell.shadeOpen = true; shade.peek = list.length ? 0 : -1; break;
            case "peek_move":
                if (list.length) shade.peek = Math.max(0, Math.min(Math.min(list.length, 8) - 1, Math.max(0, shade.peek) + (args.d || 0)));
                break;
            case "peek_activate":
                if (picked) Shell.activateNotification(picked.id);
                shade.close();
                break;
            case "peek_dismiss": if (picked) Shell.notifications.dismiss(picked.id); break;
            case "peek_clear": tear.hit(); Shell.notifications.clear(); break;
            case "peek_close": shade.close(); break;
            }
        }
    }
    Connections {
        target: Shell
        function onShadeExpandRequested() { Qt.callLater(() => shade.setExpanded(true)); }
        function onShadeChanged() {
            Shell.titan.send({event: "peek", open: Shell.shadeOpen});
            if (!Shell.shadeOpen) shade.peek = -1;
            if (Shell.shadeOpen) {
                // what the tiles and sliders show: fresh on every pull
                shade.devices.refresh("power");
                shade.readStrips();
                if (shade.brightnessStrip) shade.devices.refresh("display");
                if (shade.volumeStrip) shade.devices.refresh("audio");
                crtOff.stop(); swipeAway.stop();
                shade.expanded = false; shade.editing = false; shade.pull = 0;
                crt.xScale = 1; crt.yScale = 1; flash.opacity = 0;
                dropIn.restart();
                tear.enter();
                clock.play(); date.play(); day.play();
                shade.arrive(true);
            } else {
                dropIn.stop();
                // quiet intensities: it slides away instead of switching off like a CRT
                if (shade.swiped || Theme.quiet) { shade.swiped = false; swipeAway.restart(); tear.hit(); }
                else crtOff.restart();
            }
        }
    }

    // the world behind: dimmed, lined, with a rolling band
    ShaderEffect {
        id: veil
        anchors.fill: parent
        property color bg: Theme.bg
        property color ink: Theme.accent
        property real time: 0
        property vector2d resolution: Qt.vector2d(width, height)
        fragmentShader: "qrc:/shaders/veil.frag.qsb"
        NumberAnimation on time { from: 0; to: 100; duration: 800000; loops: Animation.Infinite; running: shade.visible && Shell.motion }
    }
    // the uncovered part below the sheet: a tap closes, a swipe up puts the shade away
    Item {
        y: sheet.y + sheet.height
        width: parent.width
        height: Math.max(0, parent.height - y)
        TapHandler { onTapped: shade.close() }
        DragHandler {
            target: null
            xAxis.enabled: false
            dragThreshold: 14
            onActiveChanged: if (!active && shade.pull < -60) { shade.swiped = true; shade.close(); } else if (!active) settle.restart()
            onActiveTranslationChanged: if (active) shade.pull = Math.min(0, activeTranslation.y)
        }
    }

    Item {
        id: sheet
        width: parent.width
        height: Math.min(shade.height - 30, body.contentHeight + 46)
        Behavior on height { enabled: Shell.motion; NumberAnimation { duration: 180; easing.type: Easing.OutExpo } }
        transform: [
            Translate { y: shade.pull < 0 ? shade.pull : Math.sqrt(shade.pull) * 5 },   // up follows, down resists
            Scale { id: crt; origin.x: sheet.width / 2; origin.y: sheet.height / 2 }
        ]

        // arrival: a short drop while the beam sweeps the picture in
        NumberAnimation { id: dropIn; target: sheet; property: "y"; from: Shell.motion ? -70 : 0; to: 0; duration: Shell.motion ? 300 : 0; easing.type: Easing.OutExpo }
        // swiped away: torn off upwards
        NumberAnimation { id: swipeAway; target: sheet; property: "y"; to: -sheet.height - 40; duration: Shell.motion ? 150 : 0; easing.type: Easing.InQuad }
        // closed: the picture collapses to a hot line, the line to a point
        SequentialAnimation {
            id: crtOff
            ParallelAnimation {
                NumberAnimation { target: crt; property: "yScale"; to: 0.006; duration: Shell.motion ? 120 : 0; easing.type: Easing.InQuad }
                NumberAnimation { target: flash; property: "opacity"; to: 1; duration: Shell.motion ? 120 : 0 }
                NumberAnimation { target: veil; property: "opacity"; to: 0.4; duration: Shell.motion ? 120 : 0 }
            }
            ParallelAnimation {
                NumberAnimation { target: crt; property: "xScale"; to: 0; duration: Shell.motion ? 110 : 0; easing.type: Easing.InExpo }
                NumberAnimation { target: veil; property: "opacity"; to: 0; duration: Shell.motion ? 110 : 0 }
            }
            ScriptAction { script: { crt.xScale = 1; crt.yScale = 1; flash.opacity = 0; veil.opacity = 1; } }
        }
        Glitch { id: tear; event: true; target: sheet; duration: 560 }

        PanelFrame {
            anchors.fill: parent
            anchors.margins: 6
            role: "panel"
            ink: Theme.accent
            fill: Theme.bg
        }
        ShaderEffect {
            property color ink: Theme.accent
            property real time: 0
            property real activity: tear.amount
            property real treatment: Theme.treatment
            property vector2d resolution: Qt.vector2d(width, height)
            anchors.fill: parent
            anchors.margins: 6
            visible: Shell.texture
            opacity: Theme.textureLevel
            fragmentShader: "qrc:/shaders/signal.frag.qsb"
        }

        Flickable {
            id: body
            objectName: "shadeContent"
            // The rolling veil is a sibling. Only changed sheet content redraws this layer.
            layer.enabled: Shell.motion
            layer.textureSize: Qt.size(Math.ceil(width * Screen.devicePixelRatio), Math.ceil(height * Screen.devicePixelRatio))
            x: 20
            y: 16
            width: parent.width - 40
            height: parent.height - 46
            contentHeight: column.implicitHeight
            // expanded it is a fixed panel, so every vertical swipe works the shade
            interactive: !shade.expanded && contentHeight > height + 1
            // a long list scrolls; pulled on past its end it hands the gesture to the shade:
            // up past the bottom puts the shade away, down past the top expands it
            boundsBehavior: Flickable.DragOverBounds
            clip: true
            // the overshoot is damped (about 2.4× less than the finger moved): scale it back
            onVerticalOvershootChanged: if (dragging) shade.pull = -verticalOvershoot * 2.4
            onDraggingChanged: if (!dragging) shade.release(-verticalOvershoot * 2.4)

            ColumnLayout {
                id: column
                width: body.width
                spacing: 10

                // the time, the date, network and battery; the pencil and the chevron
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10
                    Decode { id: clock; source: Shell.clock; font.family: Theme.display; font.pixelSize: Theme.title * 2.2; font.weight: Font.Bold; color: Theme.accent }
                    ColumnLayout {
                        spacing: 0
                        Decode { id: day; delay: 60; source: Theme.heading(Theme.date(Shell.dateTime, "dddd")); font.family: Theme.mono; color: Theme.ink; font.pixelSize: Theme.small }
                        Decode { id: date; delay: 120; source: Theme.date(Shell.dateTime, "d MMMM yyyy"); font.family: Theme.mono; color: Theme.muted; font.pixelSize: Theme.small }
                    }
                    Item { Layout.fillWidth: true }
                    TypeText {
                        text: (Shell.signalStatus.technology ? Shell.signalStatus.technology + " · " : "") + Shell.power
                        font.family: Theme.mono; color: Theme.ink
                        TapHandler { onTapped: { shade.close(); Shell.openSettingsSection("power"); } }
                    }
                    IconButton {
                        objectName: "shadeEdit"
                        visible: shade.expanded
                        glyph: "edit"
                        text: Theme.text("shadeEdit")
                        selected: shade.editing
                        onClicked: if (shade.editing) { shade.editing = false; tear.hit(); shade.arrive(true); } else shade.startEditing()
                    }
                    IconButton {
                        objectName: "shadeExpand"
                        glyph: shade.expanded ? "collapse" : "expand"
                        text: Theme.text(shade.expanded ? "shadeCollapse" : "shadeExpand")
                        onClicked: shade.setExpanded(!shade.expanded)
                    }
                }

                RowLayout {
                    visible: shade.expanded
                    Layout.fillWidth: true
                    SectionLabel {
                        objectName: "shadeQuick"
                        text: shade.editing ? Theme.text("shadeEdit") : Theme.text("quickToggles")
                        detail: shade.editing ? Theme.text("shadeEditHint") : ""
                        Layout.fillWidth: true
                    }
                    ControlButton {
                        objectName: "shadeDone"
                        visible: shade.editing
                        text: Theme.text("shadeDone")
                        onClicked: { shade.editing = false; tear.hit(); shade.arrive(true); }
                    }
                }
                GridLayout {
                    id: grid
                    columns: shade.expanded ? 3 : shade.compactCount
                    columnSpacing: 6
                    rowSpacing: 6
                    Layout.fillWidth: true
                    Repeater {
                        id: tiles
                        // the list changes only when the set is edited; state follows the data
                        model: shade.shownTiles
                        delegate: Item {
                            id: tileItem
                            required property string modelData
                            required property int index
                            readonly property var tileState: shade.tile(modelData)
                            readonly property bool member: shade.activeTiles.includes(modelData)
                            readonly property bool lit: tileState.on === true || (tileState.action === true && tap.pressed)
                            objectName: "shade-" + modelData
                            visible: shade.expanded || index < shade.compactCount
                            Accessible.role: Accessible.Button
                            Accessible.checkable: tileState.action !== true
                            Accessible.checked: tileState.on === true
                            Accessible.name: tileState.label + (tileState.state ? " · " + tileState.state : "")
                            Accessible.onPressAction: if (tileState.available) shade.activate(modelData, tileState)
                            Layout.fillWidth: true
                            Layout.preferredWidth: 10
                            Layout.preferredHeight: shade.expanded ? 60 : 52
                            opacity: !tileState.available || (shade.editing && !member) ? 0.4 : 1
                            z: move.active ? 10 : 0
                            property point lastPoint

                            Item {
                                id: face
                                width: parent.width
                                height: parent.height
                                // carried by the finger in the editor, lifted a little
                                transform: Translate {
                                    x: move.active ? move.activeTranslation.x : 0
                                    y: move.active ? move.activeTranslation.y : 0
                                }
                                scale: move.active ? 1.06 : 1
                                PanelFrame {
                                    anchors.fill: parent
                                    role: tileItem.lit ? "focus" : "panel"
                                    ink: tileItem.lit || tap.pressed ? Theme.accent : Theme.line
                                    fill: tileItem.lit ? Theme.selected : Theme.surface
                                }
                                Glyph {
                                    x: shade.expanded ? 12 : (parent.width - width) / 2
                                    anchors.verticalCenter: parent.verticalCenter
                                    name: tileItem.tileState.glyph
                                    color: tileItem.lit ? Theme.selectionInk : Theme.accent
                                }
                                ColumnLayout {
                                    visible: shade.expanded
                                    x: 44
                                    width: parent.width - 52
                                    anchors.verticalCenter: parent.verticalCenter
                                    spacing: 0
                                    Decode {
                                        id: label
                                        source: tileItem.tileState.label
                                        delay: 120 + tileItem.index * 30
                                        font.family: Theme.display
                                        color: tileItem.lit ? Theme.selectionInk : Theme.ink
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                    }
                                    TypeText {
                                        visible: tileItem.tileState.action !== true
                                        text: tileItem.tileState.state || Theme.text(tileItem.tileState.on ? "on" : "off")
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                        font.family: Theme.mono; font.pixelSize: Theme.small
                                        color: tileItem.lit ? Theme.selectionInk : Theme.muted
                                    }
                                }
                                // editing: − takes the tile out, + puts it back
                                TypeText {
                                    visible: shade.editing
                                    anchors.right: parent.right
                                    anchors.top: parent.top
                                    anchors.margins: 4
                                    text: tileItem.member ? "−" : "+"
                                    font.family: Theme.mono; font.weight: Font.Bold
                                    color: Theme.accent
                                }
                            }
                            Glitch { id: tileGlitch; target: face; duration: 300; delay: 90 + tileItem.index * 30 }
                            Connections {
                                target: shade
                                function onArrive(all) {
                                    if (!tileItem.visible || (!all && tileItem.index < shade.compactCount)) return;
                                    tileGlitch.enter(); label.play();
                                }
                            }
                            TapHandler {
                                id: tap
                                enabled: tileItem.tileState.available || shade.editing
                                onTapped: {
                                    if (shade.editing) { shade.toggleEdit(tileItem.modelData); return; }
                                    tileGlitch.delay = 0; tileGlitch.hit(); label.delay = 0; label.play();
                                    shade.activate(tileItem.modelData, tileItem.tileState);
                                }
                                onLongPressed: shade.startEditing()
                            }
                            DragHandler {
                                id: move
                                enabled: shade.editing
                                target: null
                                onActiveTranslationChanged: if (active) tileItem.lastPoint = tileItem.mapToItem(grid, centroid.position.x, centroid.position.y)
                                // the drop rebuilds the tiles: it goes last
                                onActiveChanged: if (!active) { tear.hit(); shade.dropTile(tileItem.modelData, tileItem.lastPoint, tileItem); }
                            }
                        }
                    }
                }

                // brightness and volume as the volume keys show them; each can be switched off
                // here while editing the tiles, or in Settings → Top panel
                Flow {
                    objectName: "shadeStripToggles"
                    visible: shade.editing
                    Layout.fillWidth: true
                    spacing: 6
                    Repeater {
                        model: [{key: "brightnessStrip", label: "brightness", ok: !!shade.backlight},
                                {key: "volumeStrip", label: "volume", ok: !!shade.sink}]
                        delegate: ControlButton {
                            required property var modelData
                            objectName: "shadeToggle-" + modelData.key
                            text: Theme.text(modelData.label) + " · " + Theme.text(saved[modelData.key] ? "on" : "off")
                            selected: saved[modelData.key] === true
                            enabled: modelData.ok
                            onClicked: saved[modelData.key] = !saved[modelData.key]
                        }
                    }
                }
                LevelStrip {
                    objectName: "shadeBrightness"
                    visible: shade.brightnessStrip && !!shade.backlight
                    Layout.fillWidth: true
                    label: "LUX"
                    from: 5
                    value: shade.backlight ? shade.backlight.value : 50
                    Accessible.name: Theme.text("brightness")
                    onCommitted: v => { if (shade.backlight) shade.devices.perform("brightness", {id: shade.backlight.name, value: Math.max(5, v)}); }
                }
                LevelStrip {
                    objectName: "shadeVolume"
                    visible: shade.volumeStrip && !!shade.sink
                    Layout.fillWidth: true
                    label: "VOL"
                    value: shade.sink ? shade.sink.volume : 50
                    muted: !!shade.sink && shade.sink.mute === true
                    Accessible.name: Theme.text("volume")
                    onCommitted: v => { if (shade.sink) shade.devices.perform("audioVolume", {id: shade.sink.name, input: false, value: v}); }
                }

                // what is playing
                Item {
                    objectName: "shadeMedia"
                    visible: !!shade.media.title
                    Layout.fillWidth: true
                    Layout.preferredHeight: 56
                    PanelFrame { anchors.fill: parent; role: "panel"; ink: Theme.line; fill: Theme.surface }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 6
                        spacing: 6
                        TypeText { text: shade.media.playing ? "▶" : "Ⅱ"; color: Theme.accent; font.family: Theme.mono }
                        ColumnLayout {
                            spacing: 0
                            Layout.fillWidth: true
                            TypeText { text: shade.media.title || ""; font.family: Theme.display; elide: Text.ElideRight; Layout.fillWidth: true }
                            TypeText { text: shade.media.artist || ""; visible: text.length > 0; color: Theme.muted; font.family: Theme.mono; font.pixelSize: Theme.small; elide: Text.ElideRight; Layout.fillWidth: true }
                        }
                        IconButton { glyph: "previous"; onClicked: Shell.mediaAction("previous") }
                        IconButton { glyph: shade.media.playing ? "pause" : "play"; onClicked: Shell.mediaAction("playpause") }
                        IconButton { glyph: "next"; onClicked: Shell.mediaAction("next") }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    SectionLabel { text: Theme.text("notificationsSettings"); detail: String(Shell.notifications.history.length).padStart(2, "0"); Layout.fillWidth: true }
                    ControlButton { visible: Shell.notifications.history.length > 0; text: Theme.text("clearHistory"); onClicked: { tear.hit(); Shell.notifications.clear(); } }
                }
                Repeater {
                    model: Shell.notifications.history.slice(0, shade.expanded ? 2 : 8)
                    delegate: Item {
                        id: card
                        required property var modelData
                        required property int index
                        property bool open: false
                        readonly property var extra: (modelData.actions || []).filter(a => a.id !== "default" && a.id !== "inline-reply")
                        readonly property bool canReply: (modelData.actions || []).some(a => a.id === "inline-reply")
                        readonly property bool first: shade.firstOfGroup(index)
                        readonly property int siblings: first ? shade.groupCount(modelData.app) - 1 : 0
                        objectName: "shadeNote-" + index
                        visible: first || shade.openGroups[modelData.app] === true
                        Layout.fillWidth: true
                        Layout.leftMargin: first ? 0 : 14
                        Layout.preferredHeight: visible ? note.implicitHeight + 16 : 0
                        clip: false

                        Item {
                            id: cardFace
                            width: parent.width
                            height: parent.height
                            x: swipe.active ? swipe.activeTranslation.x : 0
                            opacity: 1 - Math.min(0.8, Math.abs(x) / width)
                            Behavior on x { enabled: !swipe.active && Shell.motion; NumberAnimation { duration: 140; easing.type: Easing.OutExpo } }
                            PanelFrame {
                                anchors.fill: parent
                                role: card.index === shade.peek ? "focus" : "panel"
                                ink: swipe.active || card.index === shade.peek ? Theme.accent : Theme.line
                                fill: card.index === shade.peek ? Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.14) : Theme.surface
                            }
                            ColumnLayout {
                                id: note
                                x: 12
                                y: 8
                                width: parent.width - 24
                                spacing: 2
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 10
                                    TypeText { text: card.modelData.app; font.family: Theme.mono; font.pixelSize: Theme.small; color: Theme.accent }
                                    TypeText { text: (card.modelData.time || "") + (card.modelData.restored ? " · " + Theme.text("notifyEarlier") : ""); font.family: Theme.mono; font.pixelSize: Theme.small; color: Theme.muted }
                                    Item { Layout.fillWidth: true }
                                    // the rest of this app's notifications fold under the newest
                                    ControlButton {
                                        objectName: "shadeGroup-" + card.index
                                        visible: card.siblings > 0
                                        implicitHeight: 26
                                        text: shade.openGroups[card.modelData.app] ? "−" : Theme.text("notifyMore").arg(card.siblings)
                                        onClicked: {
                                            const g = Object.assign({}, shade.openGroups);
                                            g[card.modelData.app] = !g[card.modelData.app];
                                            shade.openGroups = g;
                                        }
                                    }
                                    Glyph {
                                        visible: !!card.modelData.body || card.extra.length > 0
                                        name: card.open ? "collapse" : "expand"
                                        color: Theme.muted
                                        width: 16; height: 16
                                    }
                                }
                                TypeText { text: card.modelData.summary; font.family: Theme.display; elide: Text.ElideRight; Layout.fillWidth: true }
                                TypeText {
                                    visible: !!card.modelData.body
                                    text: card.modelData.body || ""
                                    color: Theme.muted
                                    wrapMode: card.open ? Text.Wrap : Text.NoWrap
                                    maximumLineCount: card.open ? 6 : 1
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                                // the inline reply: typed here, the application gets the text
                                RowLayout {
                                    visible: card.open && card.canReply
                                    Layout.fillWidth: true
                                    Layout.topMargin: 4
                                    SettingInput {
                                        id: replyText
                                        objectName: "shadeReply-" + card.index
                                        placeholderText: card.modelData.replyPlaceholder || Theme.text("replyPlaceholder")
                                        Accessible.name: placeholderText
                                        Layout.fillWidth: true
                                        onAccepted: sendReply.clicked()
                                    }
                                    ControlButton {
                                        id: sendReply
                                        text: Theme.text("replySend")
                                        selected: true
                                        enabled: replyText.text.trim().length > 0
                                        onClicked: { Shell.notifications.reply(card.modelData.id, replyText.text); replyText.text = ""; }
                                    }
                                }
                                Flow {
                                    visible: card.open && card.extra.length > 0
                                    spacing: 6
                                    Layout.fillWidth: true
                                    Layout.topMargin: 4
                                    Repeater {
                                        model: card.extra
                                        delegate: ControlButton {
                                            required property var modelData
                                            text: modelData.label || modelData.id
                                            onClicked: { Shell.notifications.invoke(card.modelData.id, modelData.id); shade.close(); }
                                        }
                                    }
                                }
                            }
                        }
                        Glitch { id: noteGlitch; target: cardFace; duration: 280; delay: 160 + card.index * 40 }
                        Connections { target: shade; function onArrive(all) { if (all) noteGlitch.enter(); } }
                        TapHandler {
                            onTapped: {
                                if (Shell.activateNotification(card.modelData.id)) shade.close();
                                else if (card.modelData.body || card.extra.length || card.canReply) card.open = !card.open;
                            }
                            onLongPressed: card.open = !card.open
                        }
                        // swipe sideways to dismiss
                        DragHandler {
                            id: swipe
                            target: null
                            yAxis.enabled: false
                            onActiveChanged: if (!active && Math.abs(cardFace.x) > card.width * 0.3) {
                                noteGlitch.delay = 0; noteGlitch.hit();
                                Shell.notifications.dismiss(card.modelData.id);
                            }
                        }
                    }
                }
                TypeText { visible: Shell.notifications.history.length === 0; text: Theme.text("allQuiet"); color: Theme.muted; font.family: Theme.mono }
            }
        }

        // the bottom edge: a hot line with a runner, the grip to drag the shade by
        Item {
            id: grip
            objectName: "shadeGrip"
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 6
            height: 26
            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 18
                gradient: Gradient {
                    GradientStop { position: 0; color: "transparent" }
                    GradientStop { position: 1; color: Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.22 + Math.min(0.5, Math.abs(shade.pull) / 300)) }
                }
            }
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 2; color: Theme.accent }
            Rectangle {
                id: runner
                anchors.bottom: parent.bottom
                width: 70
                height: 2
                color: Theme.light ? Theme.ink : "white"
                visible: Shell.motion && !Theme.quiet
                SequentialAnimation on x {
                    running: shade.visible && Shell.motion && !Theme.quiet
                    loops: Animation.Infinite
                    NumberAnimation { from: -70; to: grip.width; duration: 1400; easing.type: Easing.InOutQuad }
                    PauseAnimation { duration: 900 }
                }
            }
            TypeText {
                anchors.centerIn: parent
                text: shade.pull > 40 && !shade.expanded ? "▼ ▼ ▼" : "▲ ▲ ▲"
                color: Math.abs(shade.pull) > 40 ? Theme.accent : Theme.muted
                font.family: Theme.mono; font.pixelSize: Theme.small
            }
            TapHandler { onTapped: shade.close() }
        }

        // flash of the collapsing picture
        Rectangle {
            id: flash
            anchors.fill: parent
            anchors.margins: 6
            color: Qt.lighter(Theme.accent, 1.6)
            opacity: 0
        }

        // drag the sheet: up collapses or closes, down expands
        DragHandler {
            id: sheetDrag
            enabled: !shade.editing      // in the editor a drag moves a tile
            target: null
            xAxis.enabled: false
            dragThreshold: 14
            property real travel: 0
            onActiveTranslationChanged: if (active) { travel = activeTranslation.y; shade.pull = travel; }
            onActiveChanged: if (active) travel = 0; else shade.release(travel)
        }
        NumberAnimation { id: settle; target: shade; property: "pull"; to: 0; duration: Shell.motion ? 160 : 0; easing.type: Easing.OutExpo }
    }
}
