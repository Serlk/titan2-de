import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Accessibility in one place: the text size up to 200 %, a ready "Large & clear" look, motion,
// bigger touch targets, marks on what is switched on, and the screen reader.
FocusScope {
    id: root
    ScrollView {
        anchors.fill: parent
        contentWidth: availableWidth
        clip: true
        ColumnLayout {
            width: parent.width - 4
            spacing: 9
            SectionLabel { text: Theme.text("fontSize"); detail: Math.round(Shell.textScale * 100) + "%"; Layout.fillWidth: true }
            GridLayout {
                Layout.fillWidth: true
                columns: 5
                columnSpacing: 6
                Repeater {
                    model: [0.85, 1, 1.2, 1.5, 2]
                    delegate: ControlButton {
                        required property real modelData
                        objectName: "a11y-text-" + Math.round(modelData * 100)
                        text: Math.round(modelData * 100) + "%"
                        selected: Math.abs(Shell.textScale - modelData) < 0.04
                        Layout.fillWidth: true
                        onClicked: Shell.textScale = modelData
                    }
                }
            }
            TypeText { text: Theme.text("a11ySample"); font.pixelSize: Theme.normal; wrapMode: Text.Wrap; Layout.fillWidth: true }
            ControlButton {
                objectName: "a11y-clear"
                text: Theme.text("a11yClearLook")
                selected: Shell.look === "clear"
                Layout.fillWidth: true
                onClicked: Theme.call("", "applyLook", ["clear"])
            }
            SectionLabel { text: Theme.text("a11yComfort"); Layout.fillWidth: true; Layout.topMargin: 4 }
            Repeater {
                model: [
                    {id: "motion", label: "a11yMotion", hint: "a11yMotionHint", on: !Shell.motion},
                    {id: "targets", label: "a11yTargets", hint: "a11yTargetsHint", on: Shell.largeTargets},
                    {id: "marks", label: "a11yMarks", hint: "a11yMarksHint", on: Shell.stateMarks},
                    {id: "contrast", label: "a11yContrast", hint: "a11yContrastHint", on: Shell.palette === "contrast"}]
                delegate: ColumnLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 2
                    ControlButton {
                        objectName: "a11y-" + modelData.id
                        text: Theme.text(modelData.label) + " · " + Theme.text(modelData.on ? "on" : "off")
                        selected: modelData.on
                        Layout.fillWidth: true
                        onClicked: {
                            switch (modelData.id) {
                            case "motion": Shell.motion = !Shell.motion; break;
                            case "targets": Shell.largeTargets = !Shell.largeTargets; break;
                            case "marks": Shell.stateMarks = !Shell.stateMarks; break;
                            case "contrast": Shell.palette = Shell.palette === "contrast" ? "graphite" : "contrast"; break;
                            }
                        }
                    }
                    TypeText { text: Theme.text(modelData.hint); color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true }
                }
            }
            SectionLabel { text: Theme.text("a11yReader"); Layout.fillWidth: true; Layout.topMargin: 4 }
            ControlButton {
                objectName: "a11y-reader"
                text: Theme.text("a11yReaderToggle") + " · " + Theme.text(Shell.screenReader ? "on" : "off")
                selected: Shell.screenReader
                enabled: Shell.screenReaderAvailable || Shell.screenReader
                Layout.fillWidth: true
                onClicked: Shell.screenReader = !Shell.screenReader
            }
            TypeText {
                text: Theme.text(Shell.screenReaderAvailable ? "a11yReaderHint" : "a11yReaderMissing")
                color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                Layout.fillWidth: true
                Layout.bottomMargin: 4
            }
        }
    }
}
