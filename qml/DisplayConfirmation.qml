import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

GlitchPopup {
    id: dialog
    objectName: "displayConfirmation"
    property var trial: Shell.devices.displayTrial
    width: Math.min(460, parent.width - 24)
    height: content.implicitHeight + 32
    anchors.centerIn: parent
    padding: 16
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    onClosed: { if (trial.name) Shell.devices.confirmDisplay(false); }
    onTrialChanged: { if (trial.name) open(); else close(); }
    background: PanelFrame { fill: Theme.bg; ink: Theme.accent }
    ColumnLayout {
        id: content
        width: parent.width
        spacing: 12
        TypeText { text: Theme.text("keepDisplay"); font.bold: true; Layout.fillWidth: true }
        TypeText { text: Theme.text("displayRevertHint").arg(dialog.trial.seconds || 0); wrapMode: Text.Wrap; Layout.fillWidth: true; color: Theme.muted }
        RowLayout {
            Layout.fillWidth: true
            ControlButton { text: Theme.text("revert"); Layout.fillWidth: true; onClicked: Shell.devices.confirmDisplay(false) }
            ControlButton { text: Theme.text("keep"); Layout.fillWidth: true; onClicked: Shell.devices.confirmDisplay(true) }
        }
    }
}
