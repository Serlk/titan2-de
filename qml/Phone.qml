import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Dialer, call log and contacts (ModemManager through Shell.modem; the log and the
// address book are shared with titan-phone).
FocusScope {
    id: root
    property string tab: Shell.takePhoneTab() || "dial"
    readonly property var modem: Shell.modem
    Connections {
        target: Shell
        function onPhoneTabRequested(tab) { root.tab = tab; Shell.takePhoneTab(); }
    }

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
    // the address book's card for a number (the last ten digits match: +7 / 8 written either way)
    function contactFor(number) {
        const tail = n => String(n || "").replace(/[^0-9]/g, "").slice(-10);
        if (!tail(number).length) return null;
        for (const c of Shell.contacts.search(tail(number), 10))
            if ((c.phones || []).some(p => tail(p.number) === tail(number))) return c;
        return null;
    }
    readonly property bool modalOpen: contactEditor.opened || logMenu.opened
    function back() {
        if (contactEditor.opened) { contactEditor.close(); return true; }
        if (logMenu.opened) { logMenu.close(); return true; }
        return false;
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
                    onPressAndHold: logMenu.show(item)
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
                RowLayout {
                    Layout.fillWidth: true
                    SettingInput {
                        id: search
                        Layout.fillWidth: true
                        placeholderText: Theme.text("searchContacts")
                    }
                    ControlButton {
                        objectName: "contactNew"
                        text: "+ " + Theme.text("newContact")
                        onClicked: contactEditor.edit(null, root.digits(search.text) === search.text.trim() ? search.text.trim() : "")
                    }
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
                            onClicked: if (contactRow.phone.length) root.dial(contactRow.phone); else contactEditor.edit(contactRow.modelData, "")
                            onPressAndHold: contactEditor.edit(contactRow.modelData, "")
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

    // a call in the log, held: save its number, write, or take it out of the log
    GlitchPopup {
        id: logMenu
        property var call: ({})
        function show(item) { call = item; open(); }
        objectName: "callLogMenu"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(420, (parent ? parent.width : 420) - 24)
        modal: true
        focus: true
        padding: 16
        background: PanelFrame { fill: Theme.bg; ink: Theme.accent }
        contentItem: ColumnLayout {
            spacing: 8
            TypeText {
                text: root.name(logMenu.call.number) || logMenu.call.number || Theme.text("unknownNumber")
                font.family: Theme.display; font.pixelSize: Theme.title; Layout.fillWidth: true; elide: Text.ElideRight
            }
            ControlButton {
                objectName: "callLogSave"
                visible: !!logMenu.call.number
                text: Theme.text(root.contactFor(logMenu.call.number) ? "editContact" : "saveContact")
                Layout.fillWidth: true
                onClicked: { const number = logMenu.call.number; logMenu.close(); contactEditor.edit(root.contactFor(number), number); }
            }
            ControlButton {
                visible: !!logMenu.call.number
                text: Theme.text("writeMessage")
                Layout.fillWidth: true
                onClicked: { Shell.history.openThread(logMenu.call.number); logMenu.close(); Shell.openTask("messages"); }
            }
            ControlButton {
                objectName: "callLogDelete"
                text: Theme.text("deleteFromLog")
                destructive: true
                Layout.fillWidth: true
                onClicked: { Shell.history.deleteCall(logMenu.call.id); logMenu.close(); }
            }
            ControlButton { text: Theme.text("cancel"); Layout.fillWidth: true; onClicked: logMenu.close() }
        }
    }

    // a contact: its name, its first number (the others are kept), a favourite (its calls and
    // messages come with their own pulse); a new one goes to the address book's local folder
    GlitchPopup {
        id: contactEditor
        property var card: null
        property bool confirmDelete: false
        function edit(existing, number) {
            card = existing;
            confirmDelete = false;
            nameField.text = existing ? existing.name : "";
            numberField.text = existing && existing.phones.length ? existing.phones[0].number : number || "";
            favoriteToggle.marked = existing ? !!existing.favorite : false;
            open();
            (nameField.text.length ? numberField : nameField).forceActiveFocus();
        }
        function save() {
            const name = nameField.text.trim(), number = numberField.text.trim();
            if (!name.length && !number.length) return;
            let c = card ? Object.assign({}, card) : {phones: [], emails: []};
            c.name = name.length ? name : number;
            let phones = (c.phones || []).slice();
            if (number.length) {
                if (phones.length) phones[0] = Object.assign({}, phones[0], {number: number});
                else phones.push({type: "CELL", number: number});
            } else if (phones.length) phones.shift();
            c.phones = phones;
            c.favorite = favoriteToggle.marked;
            if (Shell.contacts.save(c)) close();
        }
        objectName: "contactEditor"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(460, (parent ? parent.width : 460) - 24)
        modal: true
        focus: true
        padding: 16
        background: PanelFrame { fill: Theme.bg; ink: contactEditor.confirmDelete ? Theme.danger : Theme.accent }
        contentItem: ColumnLayout {
            spacing: 8
            TypeText {
                text: Theme.text(contactEditor.card ? "editContact" : "newContact")
                font.family: Theme.display; font.pixelSize: Theme.title; font.bold: true; Layout.fillWidth: true
            }
            TypeText { text: Theme.text("contactName"); color: Theme.muted; font.pixelSize: Theme.small }
            SettingInput {
                id: nameField
                objectName: "contactName"
                Layout.fillWidth: true
                onAccepted: numberField.forceActiveFocus()
            }
            TypeText { text: Theme.text("contactNumber"); color: Theme.muted; font.pixelSize: Theme.small }
            SettingInput {
                id: numberField
                objectName: "contactNumber"
                Layout.fillWidth: true
                inputMethodHints: Qt.ImhDialableCharactersOnly
                onAccepted: contactEditor.save()
            }
            ControlButton {
                id: favoriteToggle
                objectName: "contactFavorite"
                property bool marked: false
                text: Theme.text("favoriteContact")
                selected: marked
                Layout.fillWidth: true
                onClicked: marked = !marked
            }
            RowLayout {
                Layout.fillWidth: true
                ControlButton {
                    objectName: "contactDelete"
                    visible: !!contactEditor.card
                    text: Theme.text(contactEditor.confirmDelete ? "confirmDelete" : "delete")
                    destructive: true
                    Layout.fillWidth: true
                    onClicked: {
                        if (!contactEditor.confirmDelete) { contactEditor.confirmDelete = true; return; }
                        if (Shell.contacts.remove(contactEditor.card.path)) contactEditor.close();
                    }
                }
                ControlButton { text: Theme.text("cancel"); Layout.fillWidth: true; onClicked: contactEditor.close() }
                ControlButton {
                    objectName: "contactSave"
                    text: Theme.text("save")
                    enabled: nameField.text.trim().length > 0 || numberField.text.trim().length > 0
                    Layout.fillWidth: true
                    onClicked: contactEditor.save()
                }
            }
        }
    }
}
