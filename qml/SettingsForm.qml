import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

GlitchPopup {
    id: dialog
    property string heading: ""
    property string hint: ""
    property var fields: []
    property var values: ({})
    property bool destructive: false
    property string submitLabel: Theme.text("apply")
    property string waiting: ""      // the action it started, until Devices.performed answers
    signal submitted(var values)
    function edit(title, description, controls, danger) {
        heading = title;
        hint = description;
        fields = controls;
        let initial = {};
        for (const field of controls) {
            initial[field.key] = field.value === undefined ? "" : field.value;
            if (field.kind === "choice" && !field.choices.some(c => c.value === initial[field.key]))
                initial[field.key] = field.choices.length ? field.choices[0].value : "";
        }
        values = initial;
        destructive = danger || false;
        Shell.devices.clearMessage();
        open();
    }
    function change(key, value) { let copy = Object.assign({}, values); copy[key] = value; values = copy; }
    // the text fields in order; a physical keyboard types at once (focus on the first empty one),
    // ↵ goes to the next empty one and submits from the last
    function inputs() {
        let out = [];
        for (let i = 0; i < fieldRepeater.count; ++i) {
            const row = fieldRepeater.itemAt(i);
            if (row && row.input.visible) out.push(row.input);
        }
        return out;
    }
    function focusFrom(index) {
        const list = inputs();
        for (let i = Math.max(0, index); i < list.length; ++i)
            if (list[i].text.length === 0) { list[i].forceActiveFocus(); return true; }
        return false;
    }
    function advance(input) {
        const list = inputs();
        if (!focusFrom(list.indexOf(input) + 1)) submitted(values);
    }
    function reveal(item) {
        const flick = scroll.contentItem;
        if (!flick || flick.contentY === undefined) return;
        const y = item.mapToItem(fieldsColumn, 0, 0).y;
        if (y < flick.contentY) flick.contentY = y;
        else if (y + item.height > flick.contentY + flick.height) flick.contentY = y + item.height - flick.height;
    }
    onOpened: Qt.callLater(() => { if (!focusFrom(0)) { const list = inputs(); if (list.length) list[0].forceActiveFocus(); } })
    width: Math.min(520, (parent ? parent.width : 520) - 8)
    height: Math.min(parent.height, form.implicitHeight + 32)
    anchors.centerIn: parent
    padding: 16
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    onClosed: { fields = []; values = ({}); }
    background: PanelFrame { fill: Theme.bg; ink: dialog.destructive ? Theme.danger : Theme.accent }
    contentItem: ColumnLayout {
        id: form
        spacing: 10
        TypeText {
            text: dialog.heading
            font.family: Theme.display
            font.pixelSize: Theme.title
            font.bold: true
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        ScrollView {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: fieldsColumn.implicitHeight
            clip: true
            contentWidth: availableWidth
            ColumnLayout {
                id: fieldsColumn
                width: scroll.availableWidth
                spacing: 10
                TypeText {
                    text: dialog.hint
                    visible: text.length > 0
                    wrapMode: Text.Wrap
                    color: Theme.muted
                    font.pixelSize: Theme.small
                    Layout.fillWidth: true
                }
                Repeater {
                    id: fieldRepeater
                    model: dialog.fields
                    delegate: ColumnLayout {
                        required property var modelData
                        property alias input: textInput
                        Layout.fillWidth: true
                        spacing: 4
                        TypeText {
                            text: modelData.label
                            font.pixelSize: Theme.small
                            Layout.fillWidth: true
                        }
                        SettingInput {
                            id: textInput
                            objectName: "setting-input-" + modelData.key
                            onAccepted: dialog.advance(textInput)
                            onActiveFocusChanged: if (activeFocus) dialog.reveal(textInput)
                            visible: !modelData.kind || modelData.kind === "text"
                            Layout.fillWidth: true
                            text: modelData.value === undefined ? "" : String(modelData.value)
                            echoMode: modelData.secret ? TextInput.Password : TextInput.Normal
                            inputMethodHints: modelData.secret ? Qt.ImhSensitiveData | Qt.ImhNoPredictiveText : Qt.ImhNone
                            placeholderText: modelData.placeholder || ""
                            Accessible.name: modelData.label
                            onTextEdited: dialog.change(modelData.key, text)
                        }
                        SettingChoice {
                            visible: modelData.kind === "choice"
                            Layout.fillWidth: true
                            model: modelData.choices || []
                            textRole: "label"
                            valueRole: "value"
                            currentIndex: Math.max(0, (modelData.choices || []).findIndex(c => c.value === modelData.value))
                            onActivated: dialog.change(modelData.key, currentValue)
                            Accessible.name: modelData.label
                        }
                        ControlButton {
                            visible: modelData.kind === "toggle"
                            Layout.fillWidth: true
                            selected: Boolean(dialog.values[modelData.key])
                            text: Theme.text(selected ? "on" : "off")
                            onClicked: dialog.change(modelData.key, !selected)
                            Accessible.name: modelData.label
                        }
                    }
                }
            }
        }
        TypeText {
            visible: Shell.devices.message.length > 0
            text: Theme.text(Shell.devices.message)
            color: Theme.danger
            wrapMode: Text.Wrap
            Layout.fillWidth: true
            font.pixelSize: Theme.small
        }
        RowLayout {
            Layout.fillWidth: true
            ControlButton {
                text: Theme.text("cancel")
                Layout.fillWidth: true
                onClicked: dialog.close()
            }
            ControlButton {
                objectName: "settingsSubmit"
                text: dialog.submitLabel
                destructive: dialog.destructive
                Layout.fillWidth: true
                // pressed once: working until the answer (no second, lost press)
                working: dialog.waiting.length > 0
                enabled: dialog.waiting.length === 0
                onClicked: dialog.submitted(dialog.values)
            }
        }
    }
}
