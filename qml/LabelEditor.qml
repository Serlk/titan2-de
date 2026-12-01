import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// What this look calls things: every visible name of the shell can be renamed for the current
// look and language — "Notes" may be "Field log" in Terminal and "Блокнот" in Everyday. The
// names people meet first are listed; the search finds any other string. Empty restores.
FocusScope {
    id: root
    property string search: ""
    property var rows: []
    function reload() { Theme.call("", "labelCandidates", [search], v => rows = v || []); }
    onSearchChanged: reload()
    Component.onCompleted: reload()
    Connections {
        target: Shell
        function onLanguageChanged() { root.reload(); }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8
        TypeText {
            text: Theme.text("labelsHint").arg(Shell.lookName)
            color: Theme.muted
            font.pixelSize: Theme.small
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        RowLayout {
            Layout.fillWidth: true
            SettingInput {
                id: find
                objectName: "labelSearch"
                placeholderText: Theme.text("labelsSearch")
                Accessible.name: placeholderText
                Layout.fillWidth: true
                onTextChanged: root.search = text
            }
            ControlButton {
                objectName: "labelsReset"
                text: Theme.text("labelsReset")
                destructive: true
                enabled: Object.keys(Shell.labels).length > 0
                onClicked: Shell.resetLabels()
            }
        }
        ListView {
            id: list
            objectName: "labelList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 4
            model: root.rows
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            TypeText { anchors.centerIn: parent; visible: list.count === 0; text: Theme.text("noResults"); color: Theme.muted }
            delegate: Item {
                required property var modelData
                width: list.width
                height: 58
                PanelFrame { anchors.fill: parent; fill: Theme.surface; ink: modelData.custom ? Theme.accent : Theme.line }
                ColumnLayout {
                    x: 10; y: 4
                    width: parent.width - 20
                    spacing: 2
                    TypeText {
                        text: modelData.original + (modelData.custom ? "  →" : "")
                        color: Theme.muted
                        font.pixelSize: Theme.small
                        Layout.fillWidth: true
                    }
                    TextField {
                        objectName: "label-" + modelData.key
                        Layout.fillWidth: true
                        implicitHeight: 28
                        padding: 2
                        text: modelData.custom ? modelData.current : ""
                        placeholderText: modelData.original
                        placeholderTextColor: Qt.rgba(Theme.muted.r, Theme.muted.g, Theme.muted.b, 0.6)
                        color: Theme.ink
                        font.family: Theme.display
                        font.pixelSize: Theme.normal
                        maximumLength: 80
                        selectByMouse: true
                        Accessible.name: Theme.text("labelFor").arg(modelData.original)
                        background: Rectangle { color: "transparent"; Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: parent.parent.activeFocus ? Theme.accent : Theme.line } }
                        onEditingFinished: if (text !== (modelData.custom ? modelData.current : "")) Shell.setLabel(modelData.key, text)
                    }
                }
            }
        }
    }
}
