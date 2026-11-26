import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The Titan 2 keyboard engine (titan2-keyboard) keeps its own config.toml and
// reloads it on change; this page edits the part a user reaches for daily.
FocusScope {
    id: root
    readonly property var keyboard: Shell.keyboard
    readonly property var options: keyboard.options
    readonly property var light: Shell.keyLight

    ScrollView {
        id: scroll
        anchors.fill: parent
        contentWidth: availableWidth
        clip: true

        ColumnLayout {
            width: scroll.availableWidth
            spacing: 9

            SectionLabel { text: Theme.text("keyboardLayouts"); Layout.fillWidth: true }
            Repeater {
                model: root.keyboard.layouts
                delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 6
                    ControlButton {
                        objectName: "layout-" + modelData.id
                        text: (modelData.enabled ? modelData.position + " · " : "") + modelData.name
                        selected: modelData.enabled
                        Layout.fillWidth: true
                        onClicked: root.keyboard.setLayout(modelData.id, !modelData.enabled)
                    }
                    ControlButton {
                        // the first one keeps the column aligned
                        visible: modelData.enabled
                        enabled: modelData.position > 1
                        opacity: enabled ? 1 : 0
                        text: "↑"
                        Accessible.name: Theme.text("moveUp")
                        onClicked: root.keyboard.moveLayout(modelData.id, -1)
                    }
                }
            }
            TypeText { text: Theme.text("keyboardLayoutsHint"); color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true }

            SectionLabel { text: Theme.text("typingAssist"); Layout.fillWidth: true; Layout.topMargin: 5 }
            GridLayout {
                columns: width > 420 ? 2 : 1
                Layout.fillWidth: true
                columnSpacing: 6
                rowSpacing: 6
                Repeater {
                    model: ["suggestions", "autocorrect", "autocapitalize", "learn"]
                    delegate: ControlButton {
                        required property string modelData
                        objectName: "option-" + modelData
                        text: Theme.text("kb_" + modelData)
                        selected: root.options[modelData] === true
                        Layout.fillWidth: true
                        onClicked: root.keyboard.setOption(modelData, !selected)
                    }
                }
            }
            TypeText { text: Theme.text("typingAssistHint"); color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true }

            SectionLabel { text: Theme.text("longPress"); Layout.fillWidth: true; Layout.topMargin: 5 }
            Flow {
                Layout.fillWidth: true
                spacing: 6
                Repeater {
                    model: ["alt", "shift", "variations", "sym", "off"]
                    delegate: ControlButton {
                        required property string modelData
                        objectName: "longpress-" + modelData
                        text: Theme.text("lp_" + modelData)
                        selected: root.options.long_press === modelData
                        onClicked: root.keyboard.setOption("long_press", modelData)
                    }
                }
            }

            SectionLabel { text: Theme.text("clipboard"); Layout.fillWidth: true; Layout.topMargin: 5 }
            ControlButton {
                objectName: "option-clipboard_history"
                text: Theme.text("clipboardHistory")
                selected: root.options.clipboard_history === true
                Layout.fillWidth: true
                onClicked: root.keyboard.setOption("clipboard_history", !selected)
            }
            TypeText { text: Theme.text("clipboardHint"); color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true }

            // the keyboard's backlight (KEYBOARD-BACKLIGHT-spec): titan-gestured applies every change at once
            SectionLabel { visible: root.light.available; text: Theme.text("keyLight"); Layout.fillWidth: true; Layout.topMargin: 5 }
            TypeText { visible: root.light.available; text: Theme.text("keyLightTimeout"); color: Theme.muted; font.pixelSize: Theme.small; Layout.fillWidth: true }
            Flow {
                visible: root.light.available
                Layout.fillWidth: true
                spacing: 6
                Repeater {
                    model: root.light.timeouts
                    delegate: ControlButton {
                        required property int modelData
                        objectName: "keylight-timeout-" + modelData
                        text: modelData === 0 ? Theme.text("keyLightNever")
                            : modelData < 0 ? Theme.text("keyLightScreen")
                            : Theme.text("keyLightSeconds").replace("%1", modelData)
                        selected: root.light.timeout === modelData
                        onClicked: root.light.setTimeout(modelData)
                    }
                }
            }
            RowLayout {
                visible: root.light.available
                enabled: root.light.on
                opacity: enabled ? 1 : 0.5
                Layout.fillWidth: true
                spacing: 8
                TypeText { text: Theme.text("keyLightLevel"); Layout.preferredWidth: 96 }
                SettingSlider {
                    objectName: "keylight-level"
                    from: 8; to: 100; stepSize: 1
                    enabled: !root.light.autoLevel
                    value: root.light.level
                    Layout.fillWidth: true
                    onMoved: root.light.setLevel(Math.round(value))
                    Accessible.name: Theme.text("keyLightLevel")
                }
                TypeText {
                    text: root.light.autoLevel ? "A" : root.light.level + "%"
                    font.family: Theme.mono
                    color: Theme.accent
                    horizontalAlignment: Text.AlignRight
                    Layout.preferredWidth: 44
                }
            }
            GridLayout {
                visible: root.light.available
                enabled: root.light.on
                opacity: enabled ? 1 : 0.5
                columns: width > 420 ? 2 : 1
                Layout.fillWidth: true
                columnSpacing: 6
                rowSpacing: 6
                ControlButton {
                    objectName: "keylight-auto"
                    text: Theme.text("keyLightAuto")
                    selected: root.light.autoLevel
                    Layout.fillWidth: true
                    onClicked: root.light.setAutoLevel(!selected)
                }
                ControlButton {
                    objectName: "keylight-swipe"
                    visible: !!(Shell.device.keyboard && Shell.device.keyboard.touchSurface)
                    text: Theme.text("keyLightSwipe")
                    selected: root.light.swipe
                    Layout.fillWidth: true
                    onClicked: root.light.setSwipe(!selected)
                }
            }
            TypeText { visible: root.light.available; text: Theme.text("keyLightHint"); color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true }
        }
    }
}
