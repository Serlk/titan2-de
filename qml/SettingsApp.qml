import QtQuick
import QtQuick.Controls

// The settings program's window (src/settingsapp.cpp): the shell's settings pages, under a
// masthead, with their own dialogs (pairing, a display trial). Back goes up a level; at the
// list it closes the program, as Android's does. The shell asks for a section through
// settingsRequested (its window brought forward first).
Window {
    id: window
    objectName: "settingsWindow"
    visible: true
    width: 720
    height: 720
    color: Theme.bg
    title: Theme.text("settings")

    function show(target) {
        if (!target || !target.length) return;      // the program as it was left
        if (target.startsWith("search:")) settings.search(target.slice(7));
        else settings.navigate(target);
    }
    Component.onCompleted: Qt.callLater(() => show(settingsTarget))
    Connections {
        target: Shell
        function onSettingsRequested(target) { window.show(target); window.requestActivate(); }
    }
    Shortcut {
        sequences: ["Escape", "Back", StandardKey.Back]
        onActivated: if (!settings.back()) Qt.quit()
    }

    Item {
        id: viewport
        anchors.fill: parent
        anchors.margins: 8

        PanelFrame {
            id: masthead
            width: parent.width
            height: 30
            role: "masthead"
            ink: Theme.accent
            TypeText {
                anchors.left: parent.left
                anchors.leftMargin: Shell.style === "hardline" ? 40 : 12
                anchors.verticalCenter: parent.verticalCenter
                text: Theme.heading(Theme.text("settings"))
                font.family: Theme.display
                font.pixelSize: Theme.title
                font.weight: Font.Bold
                font.letterSpacing: Theme.headingSpacing + 1
                color: Theme.ink
            }
        }
        Settings {
            id: settings
            anchors.top: masthead.bottom
            anchors.topMargin: 8
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            focus: true
        }
        PairingDialog { parent: viewport }
        DisplayConfirmation { parent: viewport }
    }
}
