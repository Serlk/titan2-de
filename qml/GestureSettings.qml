import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtCore as QtCore

// Gestures & shade: how the screen is driven without the keys — the edge swipes (each edge on
// its own), the pull-down shade and its brightness and volume strips. The keyboard's touch
// surface and the side buttons belong to the gestures component (titan-gestured).
FocusScope {
    id: root
    readonly property var layout: Shell.panelLayout
    ScrollView {
        anchors.fill: parent
        contentWidth: availableWidth
        clip: true
        ColumnLayout {
            width: parent.width - 4
            spacing: 9
            SectionLabel { text: Theme.text("edgeSwipes"); Layout.fillWidth: true }
            Repeater {
                model: [{key: "edgeBack", label: "edgeBack", hint: "edgeBackHint"},
                        {key: "edgeHome", label: "edgeHome", hint: "edgeHomeHint"}]
                delegate: ColumnLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 2
                    ControlButton {
                        objectName: "gesture-" + modelData.key
                        text: Theme.text(modelData.label) + " · " + Theme.text(root.layout[modelData.key] !== false ? "on" : "off")
                        selected: root.layout[modelData.key] !== false
                        Layout.fillWidth: true
                        onClicked: Shell.setPanelOption(modelData.key, !selected)
                    }
                    TypeText { text: Theme.text(modelData.hint); color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true }
                }
            }
            SectionLabel { text: Theme.text("shadeSection"); Layout.fillWidth: true; Layout.topMargin: 5 }
            QtCore.Settings { id: shadeSaved; category: "shade"; property bool brightnessStrip: true; property bool volumeStrip: true }
            Repeater {
                model: [{key: "brightnessStrip", label: "brightness"}, {key: "volumeStrip", label: "volume"}]
                delegate: ControlButton {
                    required property var modelData
                    objectName: "shade-" + modelData.key
                    text: Theme.text("shadeStripOf").arg(Theme.text(modelData.label)) + " · " + Theme.text(shadeSaved[modelData.key] ? "on" : "off")
                    selected: shadeSaved[modelData.key] === true
                    Layout.fillWidth: true
                    onClicked: shadeSaved[modelData.key] = !shadeSaved[modelData.key]
                }
            }
            TypeText { text: Theme.text("shadeSectionHint"); color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true }
            TypeText {
                visible: !!(Shell.device.gestures && Shell.device.gestures.keyboardSurface)
                text: Theme.text("keyboardSurfaceHint")
                color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                Layout.fillWidth: true
                Layout.topMargin: 5
            }
        }
    }
}
