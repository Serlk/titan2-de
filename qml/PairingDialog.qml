import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

GlitchPopup {
    id: dialog
    property var request: Shell.devices.pairing
    width: Math.min(460, parent.width - 24)
    height: content.implicitHeight + 32
    anchors.centerIn: parent
    padding: 16
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    onClosed: { if (request.kind) Shell.devices.answerPairing(false); }
    onRequestChanged: {
        code.text = "";
        if (request.kind) open(); else close();
    }
    background: PanelFrame { fill: Theme.bg; ink: Theme.accent }
    ColumnLayout {
        id: content
        width: parent.width
        spacing: 12
        TypeText { text: Theme.text("bluetoothPairing"); font.bold: true; Layout.fillWidth: true }
        TypeText { text: Theme.text(dialog.request.kind === "display" ? "pairDisplayHint" : dialog.request.kind === "confirm" ? "pairConfirmHint" : "pairInputHint"); wrapMode: Text.Wrap; Layout.fillWidth: true; color: Theme.muted }
        TypeText { text: dialog.request.value || ""; visible: text.length > 0; font.family: Theme.mono; font.pixelSize: 24; Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter }
        SettingInput { id: code; visible: ["pin", "passkey"].includes(dialog.request.kind); Layout.fillWidth: true; inputMethodHints: Qt.ImhSensitiveData; Accessible.name: "PIN" }
        RowLayout {
            Layout.fillWidth: true
            ControlButton { text: Theme.text("cancel"); Layout.fillWidth: true; onClicked: Shell.devices.answerPairing(false) }
            ControlButton {
                text: Theme.text("accept"); visible: dialog.request.kind !== "display"; Layout.fillWidth: true
                // a PIN of 1–16 characters, a passkey of up to six digits (anything else the agent
                // would not take — the button said nothing then)
                enabled: dialog.request.kind === "pin" ? code.text.length >= 1 && code.text.length <= 16
                       : dialog.request.kind === "passkey" ? /^[0-9]{1,6}$/.test(code.text) : true
                onClicked: Shell.devices.answerPairing(true, code.text)
            }
        }
    }
}
