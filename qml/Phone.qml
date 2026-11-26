import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Dialer, call log and contacts (ModemManager through Shell.modem; the log and the
// address book are shared with titan-phone).
FocusScope {
    id: root
    property string tab: "dial"
    readonly property var modem: Shell.modem

    // Titan 2 letters carry the digits: W E R / S D F / X C V = 1–9, Q = 0 (no alt needed)
    function digits(text) {
        const map = {q: "0", w: "1", e: "2", r: "3", s: "4", d: "5", f: "6", x: "7", c: "8", v: "9"};
        let out = "";
        for (const ch of text.toLowerCase()) {
            if ("0123456789+*#".includes(ch)) out += ch;
            else if (map[ch]) out += map[ch];
        }
        return out;
    }
    // the SIM is the telephony's choice (one registered; the setting; the contact's last SIM),
    // else it asks; slot forces one (the hold on the call button always asks)
    function dial(number, slot) {
        if (number.length && modem.available) Shell.telephony.call(number, slot || 0);
    }
    function pick(number) { if (number.length) Shell.telephony.chooseSim("call", number, ""); }
    readonly property bool dual: modem.dual || modem.lines.length > 2
    // the contact's name, or "" (nameFor answers an unknown number with the number itself)
    function name(number) {
        const found = Shell.contacts.count >= 0 ? Shell.contacts.nameFor(number) : number;
        return found !== number ? found : "";
    }
    function when(seconds) {
        const d = new Date(seconds * 1000), today = new Date();
        return d.toDateString() === today.toDateString() ? Qt.formatTime(d, "HH:mm") : Theme.date(d, "dd.MM") + " " + Qt.formatTime(d, "HH:mm");
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            Repeater {
                model: ["dial", "log", "contacts"]
                delegate: ControlButton {
                    required property string modelData
                    objectName: "phone-tab-" + modelData
                    text: Theme.text("phone_" + modelData) + (modelData === "log" && Shell.history.missed ? " · " + Shell.history.missed : "")
                    selected: root.tab === modelData
                    Layout.fillWidth: true
                    onClicked: {
                        root.tab = modelData;
                        if (modelData === "log") Shell.history.markCallsSeen();
                    }
                }
            }
        }
        // each SIM's state: its own modem, its own line (§6.1)
        Flow {
            Layout.fillWidth: true
            spacing: 12
            visible: Shell.phoneEnabled && root.modem.service
            Repeater {
                model: root.modem.lines
                delegate: Row {
                    required property var modelData
                    visible: modelData.present || modelData.slot <= (root.dual || modelData.standby ? 2 : 1)
                    spacing: 5
                    SimBadge { line: modelData; visible: root.dual || modelData.standby; anchors.verticalCenter: parent.verticalCenter }
                    TypeText {
                        anchors.verticalCenter: parent.verticalCenter
                        text: (modelData.registered ? modelData.label : Theme.text("sim_" + modelData.indicator)) + (modelData.technology ? " " + modelData.technology : "")
                        color: modelData.registered ? Theme.muted : Theme.danger
                        font.family: Theme.mono
                        font.pixelSize: Theme.small
                    }
                    SignalBars { line: modelData; visible: modelData.present; anchors.verticalCenter: parent.verticalCenter }
                }
            }
        }
        TypeText {
            visible: text.length > 0
            text: !Shell.phoneEnabled ? Theme.text("phoneOffSession") : !root.modem.service ? Theme.text("mmUnavailable") : Theme.message(root.modem.lastError)
            color: Theme.danger
            font.family: Theme.mono
            font.pixelSize: Theme.small
            Layout.fillWidth: true
            wrapMode: Text.Wrap
        }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: ["dial", "log", "contacts"].indexOf(root.tab)

            ColumnLayout {
                spacing: 8
                SettingInput {
                    id: number
                    objectName: "dialNumber"
                    focus: root.tab === "dial"
                    Layout.fillWidth: true
                    font.pixelSize: Theme.title * 1.3
                    horizontalAlignment: TextInput.AlignHCenter
                    placeholderText: Theme.text("enterNumber")
                    inputMethodHints: Qt.ImhDialableCharactersOnly | Qt.ImhNoPredictiveText
                    onTextEdited: { const d = root.digits(text); if (d !== text) text = d; }
                    onAccepted: root.dial(text)
                    TypeText {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.rightMargin: 10
                        text: root.name(number.text)
                        color: Theme.accent
                        font.pixelSize: Theme.small
                    }
                }
                GridLayout {
                    columns: 3
                    rowSpacing: 6
                    columnSpacing: 6
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Repeater {
                        model: ["1", "2", "3", "4", "5", "6", "7", "8", "9", "*", "0", "#"]
                        delegate: ControlButton {
                            required property string modelData
                            text: modelData
                            font.pixelSize: Theme.title
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            onClicked: number.insert(number.cursorPosition, modelData)
                            onPressAndHold: if (modelData === "0") number.insert(number.cursorPosition, "+")
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    ControlButton {
                        text: "⌫"
                        Accessible.name: Theme.text("erase")
                        onClicked: number.remove(Math.max(0, number.cursorPosition - 1), number.cursorPosition)
                        onPressAndHold: number.clear()
                    }
                    ControlButton {
                        id: callButton
                        objectName: "dialCall"
                        // the SIM it will go from, when known without asking
                        readonly property int target: {
                            root.modem.registeredCount; Shell.history.callLog.count; Shell.telephony.callSim;   // re-read on these
                            return number.text.length && root.dual ? Shell.telephony.callSlot(number.text) : 0;
                        }
                        text: Theme.text("call") + (target > 0 ? " · SIM " + target : "")
                        selected: enabled
                        enabled: number.text.length > 0 && root.modem.registeredCount > 0 && !root.modem.busy
                        Layout.fillWidth: true
                        onClicked: root.dial(number.text)
                        onPressAndHold: root.pick(number.text)
                    }
                    ControlButton {
                        text: "✉"
                        Accessible.name: Theme.text("messages")
                        enabled: number.text.length > 0
                        onClicked: { Shell.history.openThread(number.text); Shell.openTask("messages"); }
                    }
                }
            }

            ListView {
                objectName: "callLog"
                clip: true
                spacing: 4
                model: Shell.history.callLog
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                TypeText { visible: parent.count === 0; text: Theme.text("noCalls"); color: Theme.muted; anchors.centerIn: parent }
                delegate: ControlButton {
                    required property var item
                    width: ListView.view.width
                    height: Math.max(Theme.touchTarget, logRow.implicitHeight + 14)
                    destructive: item.missed === 1 || item.missed === true
                    onClicked: root.dial(item.number)
                    onPressAndHold: Shell.history.deleteCall(item.id)
                    contentItem: RowLayout {
                        id: logRow
                        spacing: 10
                        TypeText { text: item.missed ? "✕" : item.incoming ? "↙" : "↗"; color: item.missed ? Theme.danger : Theme.accent; font.family: Theme.mono }
                        SimBadge { slot: root.dual ? item.slot || 0 : 0; tint: Shell.modem.line(item.slot || 0) ? Shell.modem.line(item.slot).color : "" }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            TypeText { text: root.name(item.number) || item.number || Theme.text("unknownNumber"); font.family: Theme.display; Layout.fillWidth: true; elide: Text.ElideRight }
                            TypeText {
                                text: root.when(item.started) + (item.duration > 0 ? " · " + Math.floor(item.duration / 60) + ":" + String(Math.floor(item.duration % 60)).padStart(2, "0") : "")
                                      + (item.busy ? " · " + Theme.text("lineBusy") : "")
                                color: Theme.muted; font.pixelSize: Theme.small; font.family: Theme.mono
                            }
                        }
                    }
                }
            }

            ColumnLayout {
                spacing: 8
                SettingInput {
                    id: search
                    Layout.fillWidth: true
                    placeholderText: Theme.text("searchContacts")
                }
                ListView {
                    objectName: "contactList"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 4
                    model: Shell.contacts.count >= 0 ? Shell.contacts.search(search.text, 200) : []
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                    TypeText { visible: parent.count === 0; text: Theme.text("noContacts"); color: Theme.muted; anchors.centerIn: parent; width: parent.width; wrapMode: Text.Wrap; horizontalAlignment: Text.AlignHCenter }
                    delegate: RowLayout {
                        id: contactRow
                        required property var modelData
                        readonly property string phone: modelData.phones.length ? modelData.phones[0].number : ""
                        width: ListView.view.width
                        spacing: 6
                        ControlButton {
                            Layout.fillWidth: true
                            enabled: contactRow.phone.length > 0
                            onClicked: root.dial(contactRow.phone)
                            contentItem: ColumnLayout {
                                spacing: 1
                                TypeText { text: modelData.name; font.family: Theme.display; Layout.fillWidth: true; elide: Text.ElideRight }
                                TypeText { text: contactRow.phone; color: Theme.muted; font.pixelSize: Theme.small; font.family: Theme.mono }
                            }
                        }
                        ControlButton {
                            text: "✉"
                            Accessible.name: Theme.text("messages")
                            enabled: contactRow.phone.length > 0
                            onClicked: { Shell.history.openThread(contactRow.phone); Shell.openTask("messages"); }
                        }
                    }
                }
            }
        }
    }
}
