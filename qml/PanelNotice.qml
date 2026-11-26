import QtQuick

// The panel's own messages, under it: no shell (reconnecting), an action the shell refused,
// a dialog waiting in the shell (a tap brings it back). Notifications have the shell's banner.
Window {
    id: notice
    color: "transparent"
    width: 704
    height: 40
    readonly property var s: Panel.state
    readonly property string text: !Panel.online || s.connected === false ? (Panel.strings.reconnecting || "Reconnecting…")
                                 : Panel.failed ? (Panel.strings.actionFailed || "Action failed. Try again.")
                                 : s.modal ? (Panel.strings.pendingDialog || "Return to dialog") : ""
    readonly property string action: Panel.online && !Panel.failed && s.modal ? "home" : ""
    visible: Panel.ready && text.length > 0
    onVisibleChanged: if (visible) signal.enter()
    onTextChanged: if (visible) signal.hit()

    Item {
        id: card
        anchors.fill: parent
        Glitch { id: signal; event: true; target: card; duration: 300 }
        PanelFrame { anchors.fill: parent; role: "focus"; ink: Theme.accent; fill: Theme.surface }
        Rectangle { width: 3; height: parent.height; color: Theme.accent }
        TypeText {
            anchors.verticalCenter: parent.verticalCenter
            x: 14
            width: parent.width - 28
            elide: Text.ElideRight
            text: notice.text
            font.family: Theme.mono; font.weight: Font.Bold; font.pixelSize: Theme.small
            color: Theme.accent
        }
        TapHandler { onTapped: if (notice.action) Panel.send(notice.action) }
        Accessible.role: Accessible.AlertMessage
        Accessible.name: notice.text
    }
}
