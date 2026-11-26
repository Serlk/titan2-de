import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Backup: everything that is the person's in one .fsbackup file, and back.
FocusScope {
    id: root
    property var files: Shell.backupFiles()
    property string restored: ""
    ColumnLayout {
        anchors.fill: parent
        spacing: 9
        TypeText { text: Theme.text("backupHint"); color: Theme.muted; wrapMode: Text.Wrap; Layout.fillWidth: true }
        ControlButton {
            objectName: "backupNow"
            text: Theme.text("backupNow")
            selected: true
            Layout.fillWidth: true
            onClicked: { Shell.exportBackup(); root.files = Shell.backupFiles(); }
        }
        SectionLabel { text: Theme.text("backupRestore"); detail: String(root.files.length).padStart(2, "0"); Layout.fillWidth: true; Layout.topMargin: 4 }
        TypeText { visible: !root.files.length; text: Theme.text("backupNone"); color: Theme.muted; wrapMode: Text.Wrap; Layout.fillWidth: true }
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 4
            model: root.files
            delegate: ControlButton {
                required property var modelData
                width: list.width
                text: modelData.date + " · " + modelData.size + " · " + modelData.name
                onClicked: if (Shell.importBackup(modelData.path)) root.restored = modelData.path
            }
        }
        ControlButton {
            objectName: "backupRestart"
            visible: root.restored.length > 0
            text: Theme.text("backupRestart")
            selected: true
            Layout.fillWidth: true
            onClicked: Shell.restartShell()
        }
    }
}
