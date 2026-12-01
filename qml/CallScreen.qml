import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The call, full screen. Ringing: who calls (large), on which SIM, and one slider — to the left
// answers, to the right declines (the keyboard's ← and → too); "reply by SMS" declines with a
// short message. Talking: the time, where the voice goes (earpiece, speaker, a wired headset, a
// Bluetooth hands-free device by its name — Telephony.routes, BT-CALLS-for-DE.md §4), the
// microphone, the keypad for tones, and a wide hang-up. The second line (another SIM, a
// waiting call) and the plugin's quiet notice stay as they were (modemmanager-frontend.md §4).
// Back (◁) hides the call, never hangs it up.
GlitchPopup {
    id: screen
    objectName: "callScreen"
    event: true

    readonly property var call: Shell.modem.activeCall
    readonly property var second: Shell.modem.secondCall
    readonly property var notice: Shell.telephony.lineNotice
    readonly property string callState: call.stateName || ""
    readonly property bool ringing: callState === "ringing-in" || callState === "waiting"
    readonly property bool talking: callState === "active" || callState === "held"
    readonly property bool dual: Shell.modem.dual || Theme.simLines.length > 2
    readonly property var line: call.slot ? Shell.modem.line(call.slot) : null
    readonly property string number: call.Number || ""
    readonly property string name: who(number)
    readonly property color tint: dual ? Theme.simColor(call.lineColor) : Theme.accent
    property string sheet: ""          // "" | keypad | route | reply
    property string dialed: ""
    property int seconds: 0
    function who(n) {
        const found = n ? Shell.contacts.nameFor(n) : "";
        return found && found !== n ? found : n || Theme.text("unknownNumber");
    }
    function clock(s) {
        const h = Math.floor(s / 3600), m = Math.floor(s / 60) % 60, sec = String(s % 60).padStart(2, "0");
        return h > 0 ? h + ":" + String(m).padStart(2, "0") + ":" + sec : m + ":" + sec;
    }
    function answer() { if (screen.call.path) Shell.modem.accept(screen.call.path); }
    function decline() { if (screen.call.path) Shell.modem.hangup(screen.call.path); }
    function reply(text) {
        Shell.telephony.send(screen.number, text, screen.call.slot || 0);
        screen.decline();
    }
    // two routes (earpiece, speaker): one tap switches; more (a wired or a Bluetooth headset,
    // even one that cannot take the call yet — it says why): the choice (§4.1)
    function audio() {
        if ((Shell.telephony.routes || []).length <= 2) Shell.telephony.setRoute(Shell.telephony.route === "speaker" ? "earpiece" : "speaker");
        else {
            if (sheet !== "route") Shell.telephony.refreshRoutes();
            sheet = sheet === "route" ? "" : "route";
        }
    }
    function routeRow(id) { return (Shell.telephony.routes || []).find(r => r.id === id) || ({id: id, kind: id}); }
    function routeName(r) {
        return r.kind === "bluetooth" ? (r.name || Theme.text("route_bluetooth")) : Theme.text("route_" + (r.kind || r.id || "earpiece"));
    }
    readonly property var routeNow: routeRow(Shell.telephony.route || "earpiece")
    readonly property bool hd: Shell.telephony.callCodec === "msbc" || Shell.telephony.callCodec === "lc3_swb"
    readonly property var audioNotice: Shell.telephony.audioNotice || ({})

    x: 0
    y: 0
    width: parent ? parent.width : 0
    height: parent ? parent.height : 0
    modal: true
    focus: true
    padding: 18
    closePolicy: Popup.NoAutoClose
    onCallChanged: if (!call.path) close()
    onOpened: { sheet = ""; dialed = ""; }
    onRingingChanged: if (!ringing && sheet === "reply") sheet = ""

    Timer {
        interval: 1000
        repeat: true
        running: screen.opened && screen.talking
        triggeredOnStart: true
        onTriggered: screen.seconds = Shell.telephony.activeSince > 0 ? Math.floor((Date.now() - Shell.telephony.activeSince) / 1000) : 0
    }

    // the keyboard: ← answers, → declines (as the slider); Esc/◁ hides
    contentItem: FocusScope {
        focus: true
        Keys.onLeftPressed: if (screen.ringing) screen.answer()
        Keys.onRightPressed: if (screen.ringing) screen.decline()
        Keys.onEscapePressed: if (screen.sheet.length) screen.sheet = ""; else screen.close()
        Keys.onPressed: event => {
            // tones from the keyboard while talking
            if (screen.talking && /^[0-9*#]$/.test(event.text)) {
                Shell.modem.dtmf(screen.call.path, event.text);
                screen.dialed += event.text;
                event.accepted = true;
            }
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 10

            // hide the call (back to what was open), and which SIM
            RowLayout {
                Layout.fillWidth: true
                ControlButton {
                    objectName: "callHide"
                    text: "⌄ " + Theme.text("hideCall")
                    onClicked: screen.close()
                }
                Item { Layout.fillWidth: true }
                SimBadge { visible: screen.dual && !!screen.call.slot; line: screen.line; filled: true }
                TypeText {
                    objectName: "callSim"
                    visible: screen.dual && !!screen.call.slot
                    text: (screen.ringing ? Theme.text("incomingOn") + " " : "") + (screen.call.lineTitle || "")
                    color: screen.tint
                    font.family: Theme.mono
                    font.pixelSize: Theme.small
                    elide: Text.ElideRight
                    Layout.maximumWidth: screen.width * 0.5
                }
            }

            Item { Layout.fillHeight: true; Layout.preferredHeight: 1 }

            // who
            PanelFrame {
                id: avatar
                // the keypad or the route list open: the room goes to them
                visible: screen.sheet === ""
                Layout.alignment: Qt.AlignHCenter
                implicitWidth: Math.min(112, screen.height * 0.16)
                implicitHeight: implicitWidth
                role: "focus"
                ink: screen.tint
                fill: Theme.surface
                TypeText {
                    anchors.centerIn: parent
                    text: screen.name.length && screen.name !== Theme.text("unknownNumber") && !/^[+0-9 ()-]+$/.test(screen.name)
                          ? screen.name.charAt(0).toUpperCase() : "#"
                    font.family: Theme.display
                    font.pixelSize: avatar.height * 0.45
                    font.bold: true
                    color: screen.tint
                }
                // a starred contact rings with a heartbeat of the frame
                PanelFrame {
                    id: favoriteRing
                    anchors.fill: parent
                    anchors.margins: -6
                    role: "focus"
                    ink: Theme.accent
                    visible: screen.ringing && Shell.infoEffects && Shell.contacts.favoriteFor(screen.number)
                    SequentialAnimation on opacity {
                        running: favoriteRing.visible && Shell.motion
                        loops: Animation.Infinite
                        NumberAnimation { to: 1; duration: 110 }
                        NumberAnimation { to: 0.25; duration: 140 }
                        NumberAnimation { to: 1; duration: 110 }
                        NumberAnimation { to: 0.1; duration: 640 }
                    }
                }
            }
            TypeText {
                objectName: "callName"
                text: screen.name
                font.family: Theme.display
                font.pixelSize: screen.sheet === "" ? Theme.title * 1.7 : Theme.title * 1.1
                font.bold: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
            TypeText {
                visible: screen.number.length > 0 && screen.name !== screen.number
                text: screen.number
                color: Theme.muted
                font.family: Theme.mono
                horizontalAlignment: Text.AlignHCenter
                Layout.fillWidth: true
            }
            TypeText {
                objectName: "callState"
                visible: screen.callState.length > 0
                text: screen.talking && screen.callState === "active" ? screen.clock(screen.seconds)
                      : Theme.text("call_" + screen.callState)
                color: screen.ringing ? screen.tint : screen.talking ? Theme.ink : Theme.muted
                font.family: Theme.mono
                font.pixelSize: screen.talking ? Theme.title * 1.3 : Theme.normal
                horizontalAlignment: Text.AlignHCenter
                Layout.fillWidth: true
                // ringing: it breathes
                property real pulse: 1
                opacity: screen.ringing ? pulse : 1
                SequentialAnimation on pulse {
                    running: screen.ringing && Shell.motion
                    loops: Animation.Infinite
                    NumberAnimation { to: 0.35; duration: 700 }
                    NumberAnimation { to: 1; duration: 700 }
                }
            }
            TypeText {
                visible: text.length > 0
                text: screen.line ? Theme.message(screen.line.lastError) : ""
                color: Theme.danger
                font.pixelSize: Theme.small
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }

            Item { Layout.fillHeight: true; Layout.preferredHeight: 1 }

            // the second line: another SIM ringing during this call, or a call waiting on this SIM
            PanelFrame {
                objectName: "secondLine"
                visible: !!screen.second.path
                Layout.fillWidth: true
                implicitHeight: secondColumn.implicitHeight + 16
                fill: Theme.surface
                ink: Theme.simColor(screen.second.lineColor)
                ColumnLayout {
                    id: secondColumn
                    x: 10; y: 8
                    width: parent.width - 20
                    spacing: 6
                    RowLayout {
                        Layout.fillWidth: true
                        SimBadge { slot: screen.second.slot || 0; tint: screen.second.lineColor || ""; filled: true }
                        TypeText {
                            text: (screen.second.sameLine ? Theme.text("callWaiting") : Theme.text("secondLine") + " " + (screen.second.lineTitle || ""))
                                  + " · " + screen.who(screen.second.Number || "")
                            font.bold: true
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        ControlButton {
                            objectName: "secondDecline"
                            text: Theme.text("decline")
                            destructive: true
                            Layout.fillWidth: true
                            onClicked: Shell.modem.hangup(screen.second.path)
                        }
                        ControlButton {
                            objectName: "secondAnswer"
                            visible: !screen.second.sameLine
                            text: Theme.text("endAndAnswer").arg(screen.call.lineTag || "")
                            selected: true
                            Layout.fillWidth: true
                            onClicked: Shell.modem.endAndAccept(screen.second.path)
                        }
                    }
                }
            }
            // refused by the plugin while talking here: no ringing, a quiet line
            RowLayout {
                objectName: "lineNotice"
                visible: !!screen.notice.slot
                Layout.fillWidth: true
                SimBadge { slot: screen.notice.slot || 0; tint: Shell.modem.line(screen.notice.slot || 1) ? Shell.modem.line(screen.notice.slot || 1).color : "" }
                TypeText {
                    text: Theme.text("busyNotice").arg(screen.notice.title || "").arg(screen.notice.name || screen.notice.number || Theme.text("unknownNumber")).arg(screen.notice.onTitle || "")
                    color: Theme.muted
                    font.pixelSize: Theme.small
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                ControlButton { text: "✕"; Accessible.name: Theme.text("close"); onClicked: Shell.telephony.dismissNotice() }
            }

            // where the voice will go: a hands-free device chosen at the ring (§4.5)
            TypeText {
                objectName: "callAnswerTo"
                visible: screen.ringing && screen.routeNow.kind === "bluetooth"
                text: Theme.text("answerTo").arg(screen.routeName(screen.routeNow))
                color: Theme.muted
                font.pixelSize: Theme.small
                horizontalAlignment: Text.AlignHCenter
                Layout.fillWidth: true
            }
            // the voice moved, a device came or went, a switch failed (§9)
            RowLayout {
                objectName: "audioNotice"
                visible: !!screen.audioNotice.kind
                Layout.fillWidth: true
                TypeText {
                    text: Theme.text("callAudio_" + (screen.audioNotice.kind || "moved")).arg(screen.audioNotice.name || Theme.text("route_bluetooth"))
                    color: screen.audioNotice.kind === "failed" || screen.audioNotice.kind === "lost" ? Theme.warning : Theme.muted
                    font.pixelSize: Theme.small
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                ControlButton {
                    objectName: "audioNoticeAction"
                    visible: screen.audioNotice.kind === "offer" || screen.audioNotice.kind === "failed"
                    text: Theme.text(screen.audioNotice.kind === "offer" ? "moveAudio" : "retry")
                    onClicked: Shell.telephony.setRoute(screen.audioNotice.id)
                }
                ControlButton { text: "✕"; Accessible.name: Theme.text("close"); onClicked: Shell.telephony.dismissAudioNotice() }
            }

            // ---------------------------------------------------------------- ringing
            SwipeAnswer {
                objectName: "callSwipe"
                visible: screen.ringing && screen.sheet !== "reply"
                tint: screen.tint
                Layout.fillWidth: true
                onAnswered: screen.answer()
                onDeclined: screen.decline()
            }
            ControlButton {
                objectName: "callReply"
                visible: screen.ringing && screen.number.length > 0 && screen.sheet !== "reply"
                text: Theme.text("replySms")
                Layout.alignment: Qt.AlignHCenter
                onClicked: screen.sheet = "reply"
            }
            ColumnLayout {
                visible: screen.ringing && screen.sheet === "reply"
                Layout.fillWidth: true
                spacing: 6
                Repeater {
                    model: ["quickReply1", "quickReply2", "quickReply3"]
                    delegate: ControlButton {
                        required property string modelData
                        objectName: "callReply-" + modelData
                        text: Theme.text(modelData)
                        Layout.fillWidth: true
                        onClicked: screen.reply(Theme.text(modelData))
                    }
                }
                ControlButton { text: Theme.text("cancel"); Layout.fillWidth: true; onClicked: screen.sheet = "" }
            }

            // ---------------------------------------------------------------- talking
            TypeText {
                visible: screen.sheet === "keypad"
                text: screen.dialed.length ? screen.dialed : " "
                font.family: Theme.mono
                font.pixelSize: Theme.title * 1.2
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideLeft
                Layout.fillWidth: true
            }
            GridLayout {
                visible: !screen.ringing && screen.sheet === "keypad"
                columns: 3
                rowSpacing: 4
                columnSpacing: 6
                Layout.fillWidth: true
                Repeater {
                    model: ["1", "2", "3", "4", "5", "6", "7", "8", "9", "*", "0", "#"]
                    delegate: ControlButton {
                        required property string modelData
                        objectName: "dtmf-" + modelData
                        text: modelData
                        implicitHeight: Theme.touchTarget
                        font.pixelSize: Theme.title
                        Layout.fillWidth: true
                        onClicked: { Shell.modem.dtmf(screen.call.path, modelData); screen.dialed += modelData; }
                    }
                }
            }
            ColumnLayout {
                visible: !screen.ringing && screen.sheet === "route"
                Layout.fillWidth: true
                spacing: 6
                Repeater {
                    model: Shell.telephony.routes || []
                    // a device that cannot take the call says why; the one being switched to spins,
                    // the others wait for it
                    delegate: ControlButton {
                        required property var modelData
                        objectName: "route-" + modelData.id
                        text: screen.routeName(modelData) + (modelData.available ? "" : " — " + Theme.text("routeWhy_" + (modelData.reason || "unsupported")))
                        selected: Shell.telephony.route === modelData.id
                        working: Shell.telephony.routeSwitching === modelData.id
                        enabled: modelData.available && !Shell.telephony.routeSwitching.length
                        Layout.fillWidth: true
                        onClicked: { Shell.telephony.setRoute(modelData.id); screen.sheet = ""; }
                    }
                }
            }
            RowLayout {
                visible: !screen.ringing
                Layout.fillWidth: true
                spacing: 8
                ControlButton {
                    objectName: "callAudio"
                    visible: (Shell.telephony.routes || []).length > 0
                    text: Theme.text("callAudio") + " · " + screen.routeName(screen.routeNow) + (screen.hd && screen.routeNow.kind === "bluetooth" ? " · HD" : "")
                    selected: Shell.telephony.route === "speaker" || screen.routeNow.kind === "bluetooth" || screen.sheet === "route"
                    working: Shell.telephony.routeSwitching.length > 0 || Shell.telephony.routeState === "switching"
                    implicitHeight: screen.sheet === "" ? Theme.touchTarget + 12 : Theme.touchTarget
                    Layout.fillWidth: true
                    Layout.preferredWidth: 2
                    onClicked: screen.audio()
                }
                ControlButton {
                    objectName: "callMute"
                    text: Theme.text(Shell.telephony.micMuted ? "micOff" : "micOn")
                    selected: Shell.telephony.micMuted
                    implicitHeight: screen.sheet === "" ? Theme.touchTarget + 12 : Theme.touchTarget
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    Accessible.name: Theme.text("micMute")
                    onClicked: Shell.telephony.setMicMuted(!Shell.telephony.micMuted)
                }
                ControlButton {
                    objectName: "callKeypad"
                    text: Theme.text("keypad")
                    selected: screen.sheet === "keypad"
                    implicitHeight: screen.sheet === "" ? Theme.touchTarget + 12 : Theme.touchTarget
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    onClicked: screen.sheet = screen.sheet === "keypad" ? "" : "keypad"
                }
            }
            ControlButton {
                visible: !screen.ringing
                objectName: "callHangup"
                text: Theme.text("hangUp")
                destructive: true
                implicitHeight: screen.sheet === "" ? Theme.touchTarget + 20 : Theme.touchTarget
                Layout.fillWidth: true
                onClicked: screen.decline()
            }
        }
    }

    background: Rectangle {
        color: Theme.bg
        PanelFrame {
            anchors.fill: parent
            anchors.margins: 4
            role: "panel"
            fill: "transparent"
            ink: screen.ringing ? screen.tint : Theme.line
        }
    }
}
