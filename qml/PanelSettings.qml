import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The top panel's items and size (as the status bar settings of cacode):
// every item goes left, right or is hidden; ↑ moves it within its side.
FocusScope {
    id: root
    readonly property var layout: Shell.panelLayout
    function place(id) { return layout.left.includes(id) ? "left" : layout.right.includes(id) ? "right" : "hidden"; }
    function position(id) {
        const side = layout.left.includes(id) ? layout.left : layout.right;
        return side.indexOf(id);
    }

    ScrollView {
        id: scroll
        anchors.fill: parent
        contentWidth: availableWidth
        clip: true

        ColumnLayout {
            width: scroll.availableWidth
            spacing: 9

            SectionLabel { text: Theme.text("panelHeight"); Layout.fillWidth: true }
            RowLayout {
                Layout.fillWidth: true
                Repeater {
                    model: ["compact", "normal"]
                    delegate: ControlButton {
                        required property string modelData
                        objectName: "panel-height-" + modelData
                        text: Theme.text("panel_" + modelData)
                        selected: root.layout.height === modelData
                        Layout.fillWidth: true
                        onClicked: Shell.setPanelOption("height", modelData)
                    }
                }
            }
            ControlButton {
                objectName: "panel-date"
                text: Theme.text("panelDate") + " · " + Theme.text(root.layout.date === true ? "on" : "off")
                selected: root.layout.date === true
                Layout.fillWidth: true
                onClicked: Shell.setPanelOption("date", !selected)
            }
            SectionLabel { text: Theme.text("panelItems"); Layout.fillWidth: true; Layout.topMargin: 5 }
            Repeater {
                model: ["clock", "media", "tray", "signal", "notifications", "battery"]
                delegate: RowLayout {
                    id: row
                    required property string modelData
                    readonly property string where: root.place(modelData)
                    Layout.fillWidth: true
                    spacing: 6
                    TypeText { text: Theme.text("item_" + row.modelData); Layout.fillWidth: true; Layout.minimumWidth: 90; elide: Text.ElideRight }
                    Repeater {
                        model: ["left", "right", "hidden"]
                        delegate: ControlButton {
                            required property string modelData
                            objectName: "panel-" + row.modelData + "-" + modelData
                            text: Theme.text("place_" + modelData)
                            selected: row.where === modelData
                            onClicked: Shell.setPanelItem(row.modelData, modelData)
                        }
                    }
                    ControlButton {
                        text: "↑"
                        Accessible.name: Theme.text("moveUp")
                        enabled: row.where !== "hidden" && root.position(row.modelData) > 0
                        opacity: enabled ? 1 : 0.35
                        onClicked: Shell.movePanelItem(row.modelData, -1)
                    }
                }
            }
            TypeText { text: Theme.text("panelItemsHint"); color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true }
            ControlButton { objectName: "panel-reset"; text: Theme.text("panelReset"); Layout.fillWidth: true; onClicked: Shell.resetPanel() }
        }
    }
}
