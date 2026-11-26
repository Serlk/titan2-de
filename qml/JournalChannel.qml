import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// 04 LOG: notifications with their actions, then the open tasks (built-in and windows)
Item {
    id: root
    readonly property var notices: Shell.notifications.history
    readonly property var tasks: Shell.tasks.concat(Shell.windowTasks.map(w => w.id))

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            SectionLabel { text: Theme.text("notificationsSettings"); detail: String(root.notices.length).padStart(2, "0"); Layout.fillWidth: true }
            ControlButton {
                visible: root.notices.length > 0
                text: Theme.text("clearHistory")
                onClicked: Shell.notifications.clear()
            }
        }
        ListView {
            objectName: "journalNotices"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: 2
            clip: true
            spacing: 4
            model: root.notices
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            TypeText { visible: parent.count === 0; text: Theme.text("allQuiet"); color: Theme.muted; anchors.centerIn: parent }
            delegate: ControlButton {
                id: notice
                required property var modelData
                width: ListView.view.width
                height: Math.max(Theme.touchTarget, noticeColumn.implicitHeight + 14)
                selected: !modelData.read
                onClicked: {
                    const actions = modelData.actions || [];
                    const preferred = actions.find(a => a.id === "default") || actions[0];
                    if (preferred) Shell.notifications.invoke(modelData.id, preferred.id);
                    else Shell.notifications.dismiss(modelData.id);
                }
                onPressAndHold: Shell.notifications.dismiss(modelData.id)
                contentItem: ColumnLayout {
                    id: noticeColumn
                    spacing: 1
                    RowLayout {
                        Layout.fillWidth: true
                        TypeText { text: modelData.app; font.family: Theme.mono; font.pixelSize: Theme.small; color: notice.selected ? Theme.selectionInk : Theme.accent; Layout.fillWidth: true; elide: Text.ElideRight }
                        TypeText { text: modelData.time; font.family: Theme.mono; font.pixelSize: Theme.small; color: notice.selected ? Theme.selectionInk : Theme.muted }
                    }
                    TypeText { text: modelData.summary; font.family: Theme.display; color: notice.selected ? Theme.selectionInk : Theme.ink; Layout.fillWidth: true; elide: Text.ElideRight }
                    TypeText {
                        visible: modelData.body.length > 0
                        text: modelData.body
                        font.pixelSize: Theme.small
                        color: notice.selected ? Theme.selectionInk : Theme.muted
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                    }
                }
            }
        }

        SectionLabel { text: Theme.text("tasks"); detail: String(root.tasks.length).padStart(2, "0"); Layout.fillWidth: true }
        ListView {
            objectName: "journalTasks"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: 1
            clip: true
            spacing: 4
            model: root.tasks
            delegate: ControlButton {
                required property string modelData
                required property int index
                width: ListView.view.width
                onClicked: Shell.openTask(modelData)
                onPressAndHold: Shell.closeTask(modelData)
                contentItem: RowLayout {
                    spacing: 10
                    TypeText { text: String(index + 1).padStart(2, "0"); color: Theme.muted; font.family: Theme.mono; font.pixelSize: Theme.small }
                    TypeText { text: Shell.taskName(modelData); font.family: Theme.display; Layout.fillWidth: true; elide: Text.ElideRight }
                    TypeText { text: Shell.taskDetail(modelData); color: Theme.muted; font.pixelSize: Theme.small; Layout.maximumWidth: 260; elide: Text.ElideRight }
                }
            }
        }
    }
}
