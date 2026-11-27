import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A held program tile: open it, open one more window, and how a tap behaves for this program —
// back to its window (as on Android) or a new window every time (terminals by default).
GlitchPopup {
    id: menu
    objectName: "appMenu"
    property string appId: ""
    property var info: ({})
    function show(id) {
        appId = id;
        info = Shell.appWindows(id);
        if (!info.external) return;          // a built-in tool: one page, nothing to choose
        open();
    }
    anchors.centerIn: parent
    width: Math.min(420, (parent ? parent.width : 420) - 24)
    modal: true
    focus: true
    padding: 16
    background: PanelFrame { fill: Theme.bg; ink: Theme.accent }
    contentItem: ColumnLayout {
        spacing: 8
        TypeText {
            text: menu.info.name || ""
            font.family: Theme.display; font.pixelSize: Theme.title; Layout.fillWidth: true; elide: Text.ElideRight
        }
        TypeText {
            visible: menu.info.count > 0
            text: Theme.text("openWindows").arg(menu.info.count || 0)
            font.pixelSize: Theme.small
            color: Theme.muted; Layout.fillWidth: true
        }
        ControlButton {
            objectName: "appMenuOpen"
            text: Theme.text(menu.info.count > 0 && !menu.info.many ? "backToWindow" : "openApp")
            Layout.fillWidth: true
            onClicked: { menu.close(); Shell.launchApp(menu.appId); }
        }
        ControlButton {
            objectName: "appMenuNewWindow"
            visible: menu.info.count > 0 && !menu.info.many
            text: Theme.text("newWindow")
            Layout.fillWidth: true
            onClicked: { menu.close(); Shell.launchNewWindow(menu.appId); }
        }
        ControlButton {
            objectName: "appMenuMany"
            text: Theme.text("manyWindows")
            selected: !!menu.info.many
            Layout.fillWidth: true
            onClicked: {
                Shell.setAppManyWindows(menu.appId, !menu.info.many);
                menu.info = Shell.appWindows(menu.appId);
            }
        }
        TypeText {
            text: Theme.text(menu.info.many ? "manyWindowsHint" : "oneWindowHint")
            font.pixelSize: Theme.small
            color: Theme.muted; wrapMode: Text.Wrap; Layout.fillWidth: true
        }
        ControlButton {
            objectName: "appMenuClose"
            visible: menu.info.count > 0
            text: Theme.text(menu.info.count > 1 ? "closeAllWindows" : "closeWindow")
            destructive: true
            Layout.fillWidth: true
            onClicked: {
                for (const w of menu.info.windows || []) Shell.closeTask(w);
                menu.close();
            }
        }
        ControlButton { text: Theme.text("cancel"); Layout.fillWidth: true; onClicked: menu.close() }
    }
}
