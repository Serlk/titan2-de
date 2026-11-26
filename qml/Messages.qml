import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// SMS threads and a conversation (the archive is titan-phone's messages.sqlite)
FocusScope {
    id: root
    readonly property var history: Shell.history
    readonly property bool inThread: history.thread.length > 0
    readonly property bool dual: Shell.modem.dual || Shell.modem.lines.length > 2
    readonly property bool modalOpen: smsPicker.opened
    function closeDialogs() { if (smsPicker.opened) { smsPicker.close(); return true; } return false; }
    // the reply's SIM: the one the other person last wrote to, else the setting; the chip in
    // the reply line changes it for this conversation (§5.1, §5.3); 0 — asked on send
    property int replySlot: 0
    property bool replyChosen: false
    function resetReply() {
        replyChosen = false;
        replySlot = inThread ? Shell.telephony.replySlot(history.thread) : 0;
    }
    function usableSlots() { return Shell.modem.lines.filter(l => l.canSms).map(l => l.slot); }
    function nextSim() {
        const slots = usableSlots();
        if (!slots.length) return;
        const i = slots.indexOf(replySlot);
        replySlot = slots[(i + 1) % slots.length];
        replyChosen = true;
    }
    function lineOf(slot) { return slot > 0 ? Shell.modem.line(slot) : null; }
    function sendReply() {
        const text = reply.text;
        if (!text.trim().length) return;
        if (replySlot === 0 || !(lineOf(replySlot) && lineOf(replySlot).canSms)) {
            if (!replyChosen) resetReply();
            if (replySlot === 0 || !(lineOf(replySlot) && lineOf(replySlot).canSms)) { smsPicker.ask("pick", history.thread, text); return; }
        }
        if (Shell.telephony.send(history.thread, text, replySlot)) reply.clear();
    }
    Connections {
        target: root.history
        function onThreadChanged() { root.resetReply(); }
    }
    Connections {
        target: Shell.modem
        function onChanged() { if (!root.replyChosen && root.replySlot === 0 && root.inThread) root.replySlot = Shell.telephony.replySlot(root.history.thread); }
    }
    Component.onCompleted: resetReply()
    SimPicker {
        id: smsPicker
        kind: "pick"
        onPicked: slot => { root.replySlot = slot; root.replyChosen = true; root.sendReply(); }
    }
    // "смс саша привет" on home: the thread opens with the text in the reply line
    Connections {
        target: Shell
        function onMessageDraftRequested(number, text) { if (text.length) { reply.text = text; reply.forceActiveFocus(); } }
    }
    // the contact's name, or "" (nameFor answers an unknown number with the number itself)
    function name(number) {
        const found = Shell.contacts.count >= 0 ? Shell.contacts.nameFor(number) : number;
        return found !== number ? found : "";
    }
    function when(seconds) {
        const d = new Date(seconds * 1000), today = new Date();
        return d.toDateString() === today.toDateString() ? Qt.formatTime(d, "HH:mm") : Theme.date(d, "dd.MM") + " " + Qt.formatTime(d, "HH:mm");
    }
    // ◁ / Escape inside a conversation returns to the list (Main.qml asks pages first)
    function back() {
        if (closeDialogs()) return true;
        if (!inThread) return false;
        history.openThread("");
        return true;
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8
        visible: !root.inThread

        RowLayout {
            Layout.fillWidth: true
            SettingInput {
                id: newNumber
                objectName: "newThread"
                Layout.fillWidth: true
                placeholderText: Theme.text("newMessageTo")
                inputMethodHints: Qt.ImhDialableCharactersOnly
                onAccepted: if (text.length) root.history.openThread(text)
            }
            ControlButton {
                text: Theme.text("write")
                enabled: newNumber.text.length > 0
                onClicked: root.history.openThread(newNumber.text)
            }
        }
        ListView {
            objectName: "threads"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 4
            model: root.history.threads
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            TypeText { visible: parent.count === 0; text: Theme.text("noMessages"); color: Theme.muted; anchors.centerIn: parent }
            delegate: ControlButton {
                required property var item
                width: ListView.view.width
                height: Math.max(Theme.touchTarget, threadRow.implicitHeight + 14)
                selected: item.unread > 0
                onClicked: root.history.openThread(item.number)
                onPressAndHold: root.history.deleteThread(item.number)
                contentItem: ColumnLayout {
                    id: threadRow
                    spacing: 1
                    RowLayout {
                        Layout.fillWidth: true
                        SimBadge { slot: root.dual ? item.slot || 0 : 0; tint: root.lineOf(item.slot || 0) ? root.lineOf(item.slot).color : ""; inverse: item.unread > 0 }
                        TypeText {
                            text: root.name(item.number) || item.number
                            font.family: Theme.display
                            color: item.unread > 0 ? Theme.selectionInk : Theme.ink
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                        }
                        TypeText {
                            text: (item.unread > 0 ? item.unread + " · " : "") + root.when(item.ts)
                            font.family: Theme.mono; font.pixelSize: Theme.small
                            color: item.unread > 0 ? Theme.selectionInk : Theme.muted
                        }
                    }
                    TypeText {
                        text: (item.direction === "out" ? "→ " : "") + item.text
                        color: item.unread > 0 ? Theme.selectionInk : Theme.muted
                        font.pixelSize: Theme.small
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        maximumLineCount: 1
                    }
                }
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8
        visible: root.inThread

        RowLayout {
            Layout.fillWidth: true
            IconButton { glyph: "back"; text: Theme.text("back"); onClicked: root.back() }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                TypeText { text: root.name(root.history.thread) || root.history.thread; font.family: Theme.display; font.bold: true; Layout.fillWidth: true; elide: Text.ElideRight }
                TypeText { visible: root.name(root.history.thread).length > 0; text: root.history.thread; color: Theme.muted; font.family: Theme.mono; font.pixelSize: Theme.small }
            }
            ControlButton {
                text: Theme.text("call")
                enabled: Shell.modem.registeredCount > 0 && !Shell.modem.busy
                onClicked: Shell.telephony.call(root.history.thread)
                onPressAndHold: Shell.telephony.chooseSim("call", root.history.thread, "")
            }
        }
        ListView {
            id: conversation
            objectName: "conversation"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 6
            model: root.history.messages
            onCountChanged: positionViewAtEnd()
            Component.onCompleted: positionViewAtEnd()
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            delegate: Item {
                required property var item
                readonly property bool outgoing: item.direction === "out"
                width: ListView.view.width
                height: bubble.height
                PanelFrame {
                    id: bubble
                    x: parent.outgoing ? parent.width - width : 0
                    width: Math.min(parent.width * 0.82, body.implicitWidth + 20)
                    height: body.implicitHeight + meta.implicitHeight + 16
                    readonly property bool failed: item.state === "failed"
                    fill: parent.outgoing ? Theme.surface : "transparent"
                    ink: item.state === "failed" ? Theme.danger : parent.outgoing ? Theme.accent : Theme.line
                    TypeText {
                        id: body
                        x: 10; y: 6
                        width: Math.min(implicitWidth, conversation.width * 0.82 - 20)
                        text: item.text
                        wrapMode: Text.Wrap
                    }
                    TypeText {
                        id: meta
                        anchors.right: parent.right; anchors.rightMargin: 10
                        anchors.top: body.bottom; anchors.topMargin: 2
                        text: (root.dual && item.slot > 0 ? "SIM " + item.slot + " · " : "") + root.when(item.ts)
                              + (item.state === "sending" ? " · " + Theme.text("sending")
                              : item.state === "failed" ? " · " + Theme.text("notSentRetry") : "")
                        color: item.state === "failed" ? Theme.danger : Theme.muted
                        font.family: Theme.mono; font.pixelSize: Theme.small
                    }
                    MouseArea {
                        anchors.fill: parent
                        // a failed message: a tap sends it again (never by itself, §5.1)
                        onClicked: if (bubble.failed) Shell.telephony.resend(item.id)
                        onPressAndHold: root.history.deleteMessage(item.id)
                    }
                }
            }
        }
        TypeText {
            visible: text.length > 0
            text: Theme.message(Shell.modem.lastError)
            color: Theme.danger
            font.pixelSize: Theme.small
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        RowLayout {
            Layout.fillWidth: true
            // the reply's SIM: tap — the next one that can send, hold — the list
            ControlButton {
                id: simChip
                objectName: "replySim"
                readonly property var line: root.lineOf(root.replySlot)
                visible: root.dual || root.usableSlots().length > 1
                implicitWidth: Math.max(Theme.touchTarget, chipRow.implicitWidth + 16)
                Accessible.name: Theme.text("replySim") + " " + (line ? line.title : "?")
                onClicked: root.nextSim()
                onPressAndHold: smsPicker.ask("pick", root.history.thread, "")
                contentItem: Row {
                    id: chipRow
                    spacing: 4
                    SimBadge { line: simChip.line; filled: true; anchors.verticalCenter: parent.verticalCenter }
                    TypeText {
                        anchors.verticalCenter: parent.verticalCenter
                        text: simChip.line ? (simChip.line.label || simChip.line.tag) : "SIM ?"
                        color: simChip.line ? Theme.simColor(simChip.line.color) : Theme.muted
                        font.family: Theme.mono; font.pixelSize: Theme.small
                        width: Math.min(implicitWidth, 70); elide: Text.ElideRight
                    }
                }
            }
            SettingInput {
                id: reply
                objectName: "reply"
                focus: root.inThread
                Layout.fillWidth: true
                placeholderText: Theme.text("messageText")
                onAccepted: send.clicked()
            }
            ControlButton {
                id: send
                objectName: "send"
                text: Theme.text("send")
                selected: enabled
                enabled: reply.text.trim().length > 0 && Shell.modem.available && !(simChip.line && simChip.line.smsBusy)
                onClicked: root.sendReply()
            }
        }
        // GSM-7 160/153, UCS-2 70/67 (MM splits a long text itself)
        TypeText {
            readonly property var info: Shell.telephony.smsInfo(reply.text)
            visible: reply.text.length > 0
            objectName: "smsCounter"
            text: info.left + " / " + info.parts + (info.unicode ? " · UCS-2" : "")
            color: info.parts > 1 ? Theme.accent : Theme.muted
            font.family: Theme.mono; font.pixelSize: Theme.small
            Layout.alignment: Qt.AlignRight
        }
    }
}
