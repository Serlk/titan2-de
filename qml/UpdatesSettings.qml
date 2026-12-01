import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Updates: the system's packages (PackageKit) and Flatpak applications in one list; without
// PackageKit, the software center or the command to run.
FocusScope {
    id: root
    readonly property var u: Shell.updates
    Component.onCompleted: if (!u.busy && !u.lastChecked.length) u.check()
    ColumnLayout {
        anchors.fill: parent
        spacing: 9
        RowLayout {
            Layout.fillWidth: true
            TypeText {
                // only the states that count something have a %1 (QString::arg warned for the rest)
                text: { const t = Theme.text(root.u.status); return (t.indexOf("%1") >= 0 ? t.arg(root.u.items.length) : t) + (root.u.lastChecked.length ? " · " + root.u.lastChecked : ""); }
                color: root.u.status === "updatesFailed" || root.u.status === "updatesDenied" ? Theme.danger : Theme.ink
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            ControlButton { objectName: "updatesCheck"; text: Theme.text("updatesCheckNow"); enabled: !root.u.busy; onClicked: root.u.check() }
        }
        ControlButton {
            objectName: "updatesInstall"
            visible: root.u.items.length > 0 && (root.u.backend === "packagekit" || root.u.flatpak)
            text: Theme.text("updatesInstallAll").arg(root.u.items.length)
            selected: true
            enabled: !root.u.busy
            Layout.fillWidth: true
            onClicked: root.u.install()
        }
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 2
            model: root.u.items
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            delegate: RowLayout {
                required property var modelData
                width: list.width
                TypeText { text: modelData.name; font.family: Theme.mono; Layout.fillWidth: true }
                TypeText { text: modelData.version; color: Theme.muted; font.family: Theme.mono; font.pixelSize: Theme.small }
                TypeText { text: modelData.source === "flatpak" ? "Flatpak" : Theme.text("updatesSystem"); color: Theme.accent; font.pixelSize: Theme.small }
            }
        }
        ControlButton {
            visible: root.u.softwareCenter.length > 0
            text: Theme.text("updatesOpenCenter")
            Layout.fillWidth: true
            onClicked: Shell.openApp(root.u.softwareCenter)
        }
        TypeText {
            visible: root.u.backend !== "packagekit" && root.u.manualCommand.length > 0
            text: Theme.text("updatesManualHint") + "\n" + root.u.manualCommand
            color: Theme.muted
            font.family: Theme.mono
            font.pixelSize: Theme.small
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
    }
}
