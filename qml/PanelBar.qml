import QtQuick
import QtQuick.Layouts

// The panel bar (field-signal-panel, its own process): the clock, now playing, the signal of
// both SIMs, the bell with its unread count, the battery / Field controls. The items and
// their sides come from Settings → Top panel (state.layout). A tap on an item acts; a swipe
// down pulls the shade; a long press outside the items configures the panel.
Window {
    id: bar
    objectName: "panelBar"
    color: "transparent"
    width: 720
    readonly property var s: Panel.state
    // A new state map must not replace Repeater models when only the clock changed.
    // A primitive value comparison keeps the parsed layout (and its delegates) alive.
    readonly property string layoutKey: JSON.stringify(s.layout || ({}))
    readonly property var layout: JSON.parse(layoutKey)
    readonly property bool slim: (layout.height || "compact") !== "normal"
    readonly property bool compact: slim || width < 600
    readonly property int target: slim ? 32 : 44
    height: target + 2
    visible: Panel.ready
    readonly property var leftItems: layout.left || ["clock", "media"]
    readonly property var rightItems: (layout.right || ["tray", "signal", "notifications", "battery"]).filter(i => !leftItems.includes(i))
    readonly property int unread: s.unread || 0
    readonly property bool low: Panel.infoEffects !== false && s.batteryLevel !== undefined && s.batteryLevel >= 0 && s.batteryLevel < 15 && !s.charging

    // arrival and reconnection come through the scan beam; a new notification jolts the bell
    signal newNotification()
    onUnreadChanged: if (unread > 0) newNotification()
    Connections {
        target: Panel
        function onStateChanged() { if (Panel.online && !bar.wasOnline) { bar.wasOnline = true; arrive.enter(); } if (!Panel.online) bar.wasOnline = false; }
    }
    property bool wasOnline: false

    Item {
        id: body
        anchors.fill: parent
        opacity: Panel.online ? 1 : 0.55
        Glitch { id: arrive; event: true; target: body; duration: 420 }

        Rectangle { anchors.fill: parent; color: Theme.bg }
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 2; color: Theme.accent }
        // a faint signal along the bottom edge: the deck is live
        Rectangle {
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 2
            width: parent.width
            height: 1
            color: Theme.accent
            opacity: Panel.online ? 0.25 : 0
        }

        // swipe down — the shade; hold outside the items — the panel's settings
        DragHandler {
            target: null
            xAxis.enabled: false
            property bool pulled: false
            onActiveChanged: if (!active) pulled = false
            onActiveTranslationChanged: if (active && !pulled && activeTranslation.y > 24) { pulled = true; Panel.send("shade"); }
        }
        TapHandler { onLongPressed: Panel.send("configure") }

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 8
            anchors.rightMargin: 4
            anchors.bottomMargin: 2
            spacing: bar.compact ? 4 : 8
            Repeater { model: bar.leftItems; delegate: itemLoader }
            Item { Layout.fillWidth: true }
            Repeater { model: bar.rightItems; delegate: itemLoader }
        }
    }

    Component {
        id: itemLoader
        Loader {
            required property string modelData
            objectName: "panelItem-" + modelData
            Layout.fillHeight: true
            Layout.maximumWidth: modelData === "media" ? bar.width * 0.4 : -1
            sourceComponent: ({clock: clockItem, media: mediaItem, tray: trayItem, signal: signalItem, notifications: bellItem, battery: deckItem})[modelData] || null
        }
    }

    // the time (and the date when asked); it decodes as the minute turns
    Component {
        id: clockItem
        Item {
            implicitWidth: clockText.implicitWidth + 4
            Decode {
                id: clockText
                anchors.verticalCenter: parent.verticalCenter
                source: ((bar.layout.date && bar.s.date) ? bar.s.date + " · " : "") + (bar.s.clock || "—:—")
                onSourceChanged: play()
                duration: 260
                font.family: Theme.mono; font.weight: Font.Bold; font.pixelSize: Theme.normal
                color: Theme.ink
            }
        }
    }

    // now playing: a tap plays or pauses
    Component {
        id: mediaItem
        Item {
            id: media
            readonly property var track: bar.s.media || ({})
            readonly property string line: (track.playing ? "⏸ " : "▶ ") + (track.title || "") + (track.artist ? " — " + track.artist : "")
            visible: !!track.title
            // the title's own width, measured apart from the shown text (that one is elided to
            // this item's width: measuring it would loop)
            implicitWidth: track.title ? Math.min(mediaMetrics.advanceWidth + 12, bar.width * 0.4) : 0
            TextMetrics { id: mediaMetrics; font.family: Theme.mono; font.pixelSize: Theme.small; text: media.line }
            Rectangle { anchors.fill: parent; anchors.topMargin: 4; anchors.bottomMargin: 4; color: "transparent"; border.color: mediaTap.pressed ? Theme.accent : "transparent" }
            TypeText {
                id: mediaText
                anchors.verticalCenter: parent.verticalCenter
                x: 6
                width: parent.width - 12
                elide: Text.ElideRight
                text: parent.line
                font.family: Theme.mono; font.pixelSize: Theme.small
                color: Theme.ink
            }
            TapHandler { id: mediaTap; onTapped: Panel.send("media") }
        }
    }

    // the signal: one indicator per modem (SIM 1, SIM 2 — each from its own modem), its number in
    // the SIM's color, four bars (grey when not recent or the radio is off), R roaming, the
    // technology; ⇅ — SIM 1's mobile data (! when it should be up and is not); ✈ airplane mode
    Component {
        id: signalItem
        Item {
            id: signalBox
            readonly property string signalKey: JSON.stringify(bar.s.signal || ({}))
            readonly property var sig: JSON.parse(signalKey)
            readonly property var slots: (sig.slots || []).filter(x => x.present || x.slot === 1 || x.indicator === "standby")
            readonly property bool numbered: (sig.slots || []).filter(x => x.present || x.indicator === "standby").length > 1
            readonly property var wifi: bar.s.wifi || ({})
            readonly property var hotspot: bar.s.hotspot || ({})
            readonly property bool sharing: hotspot.state !== undefined && hotspot.state !== "off" && hotspot.state !== "stopping"
            readonly property var bluetooth: bar.s.bluetooth || []
            readonly property var privacy: bar.s.privacy || ({})
            visible: sig.slots !== undefined || wifi.connected === true || sharing || bluetooth.length > 0
                     || privacy.camera === true || privacy.gnss === true
            implicitWidth: visible ? row.implicitWidth + 4 : 0
            function mark(x) {
                switch (x.indicator) {
                case "no-sim": return "✕";
                case "locked": return "PIN";
                case "emergency": return "SOS";
                case "off": return "○";
                case "searching": return "…";
                case "no-modem": case "no-service": case "failed": case "standby": return "–";
                default: return "";
                }
            }
            Row {
                id: row
                anchors.verticalCenter: parent.verticalCenter
                spacing: 7
                TypeText {
                    visible: signalBox.sig.airplane === true
                    anchors.verticalCenter: parent.verticalCenter
                    text: "✈"
                    font.pixelSize: Theme.small; color: Theme.ink
                }
                // privacy, as on Android: a camera in use, the satellite receiver on — in the accent,
                // first in the row (they must not hide behind the rest)
                Row {
                    objectName: "panelPrivacy"
                    visible: signalBox.privacy.camera === true || signalBox.privacy.gnss === true
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 3
                    height: 13
                    Item {
                        objectName: "panelCamera"
                        visible: signalBox.privacy.camera === true
                        width: 15; height: 15
                        anchors.bottom: parent.bottom
                        Glyph { anchors.centerIn: parent; name: "camera"; color: Theme.accent; scale: 15 / 22 }
                    }
                    Item {
                        objectName: "panelGnss"
                        visible: signalBox.privacy.gnss === true
                        width: 13; height: 15
                        anchors.bottom: parent.bottom
                        Glyph { anchors.centerIn: parent; name: "location"; color: Theme.accent; scale: 14 / 22 }
                    }
                }
                // Bluetooth: its mark while a device is connected; a battery for each that reports one
                // (headphones, a watch), low ones in danger
                Row {
                    objectName: "panelBluetooth"
                    visible: signalBox.bluetooth.length > 0
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 3
                    height: 13
                    Item {
                        width: 11; height: 15
                        anchors.bottom: parent.bottom
                        Glyph { anchors.centerIn: parent; name: "bluetooth"; color: Theme.ink; scale: 14 / 22 }
                    }
                    Repeater {
                        model: signalBox.bluetooth.filter(d => d.battery >= 0).slice(0, 2)
                        delegate: Row {
                            required property var modelData
                            spacing: 1
                            height: 13
                            anchors.bottom: parent.bottom
                            Item {
                                visible: modelData.kind === "audio"
                                width: 11; height: 13
                                Glyph { anchors.centerIn: parent; name: "headphones"; color: Theme.ink; scale: 11 / 22 }
                            }
                            // a small battery: its level filled in
                            Item {
                                width: 14; height: 8
                                anchors.bottom: parent.bottom
                                anchors.bottomMargin: 2
                                Rectangle { x: 0; width: 12; height: 8; color: "transparent"; border.width: 1; border.color: Theme.ink }
                                Rectangle { x: 12; y: 2.5; width: 2; height: 3; color: Theme.ink }
                                Rectangle {
                                    x: 2; y: 2; height: 4
                                    width: Math.max(1, 8 * Math.min(100, modelData.battery) / 100)
                                    color: modelData.battery <= 15 ? Theme.danger : Theme.ink
                                }
                            }
                        }
                    }
                }
                // the hotspot: its mark (blinking while it starts), VPN beside it in the VPN mode, the devices
                Row {
                    objectName: "panelHotspot"
                    visible: signalBox.sharing
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 2
                    height: 13
                    Item {
                        width: 15; height: 15
                        anchors.bottom: parent.bottom
                        Glyph {
                            id: hotspotMark
                            anchors.centerIn: parent
                            name: "hotspot"
                            color: Theme.accent
                            scale: 15 / 22
                            SequentialAnimation on opacity {
                                running: signalBox.hotspot.state !== "on" && signalBox.sharing && Shell.motion !== false
                                loops: Animation.Infinite
                                NumberAnimation { to: 0.3; duration: 400 } NumberAnimation { to: 1; duration: 400 }
                                onRunningChanged: if (!running) hotspotMark.opacity = 1
                            }
                        }
                    }
                    TypeText {
                        visible: signalBox.hotspot.vpn === true
                        text: "VPN"
                        anchors.bottom: parent.bottom
                        font.family: Theme.mono; font.pixelSize: Theme.small * 0.75; font.bold: true
                        color: Theme.accent
                    }
                    TypeText {
                        visible: (signalBox.hotspot.clients || 0) > 0
                        text: signalBox.hotspot.clients || ""
                        anchors.bottom: parent.bottom
                        font.family: Theme.mono; font.pixelSize: Theme.small * 0.8
                        color: Theme.ink
                    }
                }
                // Wi-Fi: a fan of three arcs lit by the signal; ! — connected, no internet through it
                Row {
                    objectName: "panelWifi"
                    visible: signalBox.wifi.connected === true
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 1
                    height: 13
                    Canvas {
                        id: wifiFan
                        readonly property int level: Math.min(3, Math.ceil((signalBox.wifi.signal || 0) / 25))
                        readonly property color on: signalBox.wifi.limited === true ? Theme.muted : Theme.ink
                        readonly property color off: Theme.line
                        width: 17; height: 13
                        anchors.bottom: parent.bottom
                        onLevelChanged: requestPaint()
                        onOnChanged: requestPaint()
                        onOffChanged: requestPaint()
                        onPaint: {
                            const ctx = getContext("2d");
                            ctx.reset();
                            const cx = width / 2, cy = height - 1;
                            ctx.fillStyle = level > 0 ? on : off;          // the dot
                            ctx.fillRect(cx - 1.5, cy - 2.5, 3, 3);
                            ctx.lineWidth = 2;
                            for (let i = 1; i <= 3; ++i) {
                                ctx.strokeStyle = i < level + 1 ? on : off;
                                ctx.beginPath();
                                ctx.arc(cx, cy, 1.5 + i * 3.4, Math.PI * 1.25, Math.PI * 1.75);
                                ctx.stroke();
                            }
                        }
                    }
                    TypeText {
                        visible: signalBox.wifi.limited === true
                        text: "!"
                        anchors.bottom: parent.bottom
                        font.family: Theme.mono; font.pixelSize: Theme.small * 0.85; font.bold: true
                        color: Theme.danger
                    }
                }
                Repeater {
                    model: signalBox.sig.airplane === true ? [] : signalBox.slots
                    delegate: Row {
                        required property var modelData
                        objectName: "panelSignal-" + modelData.slot
                        readonly property bool live: modelData.indicator === "registered" || modelData.indicator === "roaming"
                        spacing: 2
                        height: 13
                        anchors.verticalCenter: parent.verticalCenter
                        TypeText {
                            visible: signalBox.numbered
                            anchors.bottom: parent.bottom
                            text: modelData.slot <= 2 ? modelData.slot : (modelData.tag || "?").charAt(0)
                            font.family: Theme.mono; font.pixelSize: Theme.small * 0.8; font.bold: true
                            color: parent.live ? Theme.simColor(modelData.color) : Theme.muted
                        }
                        SignalBars {
                            visible: parent.live || modelData.indicator === "emergency"
                            level: Math.max(0, modelData.bars)
                            recent: modelData.recent === true
                            roaming: modelData.roaming === true
                            anchors.bottom: parent.bottom
                        }
                        TypeText {
                            visible: text.length > 0
                            text: signalBox.mark(modelData)
                            anchors.bottom: parent.bottom
                            font.family: Theme.mono; font.pixelSize: Theme.small * 0.85
                            color: modelData.indicator === "locked" || modelData.indicator === "no-sim" ? Theme.danger : Theme.muted
                        }
                        TypeText {
                            visible: parent.live && !!modelData.technology
                            text: modelData.technology || ""
                            anchors.bottom: parent.bottom
                            font.family: Theme.mono; font.pixelSize: Theme.small * 0.85
                            color: Theme.ink
                        }
                        TypeText {
                            visible: modelData.slot === 1 && (signalBox.sig.data === true || signalBox.sig.dataStalled === true)
                            text: signalBox.sig.dataStalled === true ? "⇅!" : "⇅"
                            anchors.bottom: parent.bottom
                            font.family: Theme.mono; font.pixelSize: Theme.small * 0.85
                            color: signalBox.sig.dataStalled === true ? Theme.danger : Theme.ink
                        }
                    }
                }
            }
        }
    }

    // the tray: the applications' status icons, in the palette; tap activates, hold opens the menu
    Component {
        id: trayItem
        Row {
            objectName: "panelTray"
            readonly property var items: typeof Tray !== "undefined" ? Tray.items : []
            spacing: 2
            visible: items.length > 0
            Repeater {
                model: parent.items
                delegate: Item {
                    required property var modelData
                    width: bar.target - 6
                    height: bar.target
                    Accessible.role: Accessible.Button
                    Accessible.name: modelData.title
                    Accessible.onPressAction: Tray.activate(modelData.key)
                    AppIcon {
                        anchors.centerIn: parent
                        width: Math.round(bar.target * 0.55); height: width
                        entry: ({iconName: (modelData.icon || "").replace("file://", ""), icon: "app"})
                        color: modelData.status === "NeedsAttention" ? Theme.accent : Theme.ink
                    }
                    TapHandler {
                        onTapped: Tray.activate(modelData.key)
                        onLongPressed: Panel.send("traymenu:" + modelData.key)
                    }
                    TapHandler { acceptedButtons: Qt.RightButton; onTapped: Panel.send("traymenu:" + modelData.key) }
                    TapHandler { acceptedButtons: Qt.MiddleButton; onTapped: Tray.secondary(modelData.key) }
                }
            }
        }
    }

    // the bell: the unread count; a tap — the shade
    Component {
        id: bellItem
        Item {
            implicitWidth: bar.target
            Item {
                id: bell
                anchors.centerIn: parent
                width: 22; height: 22
                Glitch { id: bellTear; event: true; target: bell; duration: 300 }
                Connections { target: bar; function onNewNotification() { bellTear.hit(); } }
                Glyph { anchors.centerIn: parent; name: "bell"; color: bellTap.pressed ? Theme.accent : Theme.ink }
                Rectangle {
                    visible: bar.unread > 0
                    anchors.right: parent.right; anchors.top: parent.top
                    anchors.rightMargin: -6; anchors.topMargin: -4
                    width: Math.max(12, count.implicitWidth + 4); height: 12
                    color: Theme.accent
                    TypeText { id: count; anchors.centerIn: parent; text: bar.unread > 99 ? "99+" : bar.unread; font.family: Theme.mono; font.pixelSize: 9; color: Theme.bg }
                }
            }
            TapHandler { id: bellTap; onTapped: Panel.send("shade") }
            Accessible.name: (Panel.strings.notifications || "Notifications") + " · " + bar.unread
        }
    }

    // the battery and Field controls
    Component {
        id: deckItem
        Item {
            implicitWidth: deckText.implicitWidth + 16
            PanelFrame {
                anchors.fill: parent
                anchors.topMargin: 3; anchors.bottomMargin: 3
                role: "panel"
                ink: deckTap.pressed ? Theme.accent : Theme.line
                fill: deckTap.pressed ? Theme.surface : "transparent"
            }
            TypeText {
                id: deckText
                anchors.centerIn: parent
                text: (bar.s.power || "—") + (bar.compact ? "" : " / " + (Panel.strings.deck || "DECK"))
                font.family: Theme.mono; font.pixelSize: Theme.small
                // effects as information: under 15 % the readout takes the danger color
                color: bar.low ? Theme.danger : Theme.ink
            }
            // charging: a scan line runs up across the readout (a second sign besides "%")
            Item {
                anchors.fill: parent
                anchors.topMargin: 3; anchors.bottomMargin: 3
                clip: true
                visible: bar.s.charging === true && Panel.infoEffects !== false && Shell.motion === true
                Rectangle {
                    id: chargeScan
                    width: parent.width
                    height: 2
                    color: Theme.accent
                    opacity: 0.7
                    NumberAnimation on y {
                        running: chargeScan.visible
                        from: chargeScan.parent.height; to: -2
                        duration: 1600
                        loops: Animation.Infinite
                    }
                }
            }
            Accessible.role: Accessible.Button
            Accessible.name: (Panel.strings.controls || "Controls") + " · " + (bar.s.power || "")
                             + (bar.s.charging ? " · ⚡" : "")
            TapHandler { id: deckTap; onTapped: Panel.send("controls") }
        }
    }
}
