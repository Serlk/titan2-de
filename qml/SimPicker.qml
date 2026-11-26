import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Which SIM: each card with its name, color and signal; a SIM off the network can't be picked.
// ask(kind, number, text): kind "call" calls, "sms" sends the waiting text; "pick" only emits
// picked(slot) (the reply SIM of a conversation). Digits 1 / 2 choose by keyboard.
GlitchPopup {
    id: picker
    property string kind: "call"
    property string number: ""
    property string message: ""
    signal picked(int slot)
    objectName: "simPicker"
    anchors.centerIn: parent
    width: Math.min(400, (parent ? parent.width : 400) - 24)
    modal: true
    focus: true
    padding: 16

    function usable(line) { return picker.kind === "call" ? line.canCall : line.canSms; }
    function ask(kind, number, text) {
        picker.kind = kind;
        picker.number = number || "";
        picker.message = text || "";
        open();
    }
    function choose(slot) {
        close();
        if (kind === "call") Shell.telephony.call(number, slot);
        else if (kind === "sms") Shell.telephony.send(number, message, slot);
        picked(slot);
    }

    contentItem: ColumnLayout {
        spacing: 8
        Keys.onPressed: event => {
            const slot = parseInt(event.text);
            const line = Shell.modem.line(slot);
            if (line && picker.usable(line)) { picker.choose(slot); event.accepted = true; }
        }
        focus: true
        TypeText {
            text: Theme.text(picker.kind === "sms" ? "chooseSimSms" : picker.kind === "call" ? "chooseSimCall" : "chooseSim")
            font.family: Theme.display
            font.bold: true
            Layout.fillWidth: true
        }
        TypeText {
            visible: picker.number.length > 0
            text: (Shell.contacts.nameFor(picker.number) !== picker.number ? Shell.contacts.nameFor(picker.number) + " · " : "") + picker.number
            color: Theme.muted
            font.family: Theme.mono
            font.pixelSize: Theme.small
            Layout.fillWidth: true
            elide: Text.ElideRight
        }
        Repeater {
            model: Shell.modem.lines
            delegate: ControlButton {
                id: option
                required property var modelData
                readonly property var line: modelData
                visible: line.present || line.slot <= 2
                objectName: "simChoice" + line.slot
                enabled: picker.usable(line)
                Layout.fillWidth: true
                implicitHeight: Math.max(Theme.touchTarget + 8, optionRow.implicitHeight + 14)
                onClicked: picker.choose(line.slot)
                contentItem: RowLayout {
                    id: optionRow
                    spacing: 10
                    SimBadge { line: option.line; filled: option.enabled; dim: !option.enabled }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 1
                        TypeText { text: option.line.title; font.family: Theme.display; Layout.fillWidth: true; elide: Text.ElideRight }
                        TypeText {
                            text: Theme.text("sim_" + option.line.indicator) + (option.line.technology ? " · " + option.line.technology : "")
                            color: Theme.muted; font.pixelSize: Theme.small; font.family: Theme.mono
                        }
                    }
                    SignalBars { line: option.line }
                }
            }
        }
        ControlButton { text: Theme.text("cancel"); Layout.fillWidth: true; onClicked: picker.close() }
    }
    background: PanelFrame { fill: Theme.bg; ink: Theme.accent }
}
