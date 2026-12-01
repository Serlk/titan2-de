import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Backup: everything that is the person's in one .fsbackup file, and back.
FocusScope {
    id: root
    property var files: []
    function reload() { Theme.call("", "backupFiles", [], v => root.files = v || []); }
    Component.onCompleted: reload()
    property string restored: ""
    property string asking: ""        // the file a restore is asked for
    ColumnLayout {
        anchors.fill: parent
        spacing: 9
        TypeText { text: Theme.text("backupHint"); color: Theme.muted; wrapMode: Text.Wrap; Layout.fillWidth: true }
        ControlButton {
            objectName: "backupNow"
            text: Theme.text("backupNow")
            selected: true
            Layout.fillWidth: true
            onClicked: Theme.call("", "exportBackup", [], () => root.reload())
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
                selected: root.asking === modelData.path
                // a restore overwrites settings and files: asked first, never one tap
                onClicked: root.asking = root.asking === modelData.path ? "" : modelData.path
            }
        }
        SettingCard {
            visible: root.asking.length > 0
            Layout.fillWidth: true
            TypeText { text: Theme.text("backupRestoreAsk"); color: Theme.warning; wrapMode: Text.Wrap; Layout.fillWidth: true }
            RowLayout {
                Layout.fillWidth: true
                ControlButton { text: Theme.text("cancel"); Layout.fillWidth: true; onClicked: root.asking = "" }
                ControlButton {
                    objectName: "backupRestoreConfirm"
                    text: Theme.text("backupRestore"); destructive: true; Layout.fillWidth: true
                    onClicked: {
                        const path = root.asking;
                        root.asking = "";
                        Theme.call("", "importBackup", [path], ok => { if (ok) root.restored = path; });
                    }
                }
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
