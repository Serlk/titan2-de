import QtQuick
import QtQuick.Layouts

// The recents: a grid of cards, two across (the square screen shows four at once), the most
// recently used first. A card is the program's last view — captured when it was left for the
// shell or for another program — under its icon and name; the shell's own sections show what
// they hold. Tap opens, a swipe sideways closes, hold opens the menu; "Close all" below.
// Keys: arrows move, ↵ opens, Delete / D closes, ☰ the menu.
FocusScope {
    id: root

    signal taskContext(string id)
    property int previewRevision: 0
    Connections {
        target: Shell
        function onSnapshotsChanged() { root.previewRevision++; }
    }

    readonly property int columns: 2
    readonly property real gap: 8

    function restoreSelection() {
        cards.currentIndex = Shell.overviewIndex;
        if (cards.currentIndex >= 0) cards.positionViewAtIndex(cards.currentIndex, GridView.Contain);
    }
    function move(delta) {
        if (cards.count === 0) return;
        Shell.overviewIndex = Math.max(0, Math.min(cards.count - 1, Math.max(0, Shell.overviewIndex) + delta));
    }
    function current() { return cards.currentIndex >= 0 ? Shell.tasks[cards.currentIndex] : ""; }

    Component.onCompleted: restoreSelection()
    Keys.onLeftPressed: move(-1)
    Keys.onRightPressed: move(1)
    Keys.onUpPressed: move(-columns)
    Keys.onDownPressed: move(columns)
    Keys.onReturnPressed: if (current().length) Shell.openTask(current())
    Keys.onEnterPressed: if (current().length) Shell.openTask(current())
    Keys.onDeletePressed: if (current().length) Shell.closeTask(current())
    Keys.onMenuPressed: if (current().length) root.taskContext(current())
    Keys.onPressed: (event) => {
        if (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier) && current().length) {
            root.taskContext(current());
            event.accepted = true;
        } else if (event.key === Qt.Key_D && !(event.modifiers & (Qt.ControlModifier | Qt.AltModifier)) && current().length) {
            Shell.closeTask(current());
            event.accepted = true;
        }
    }

    Connections {
        target: Shell
        function onTaskSelectionChanged() { root.restoreSelection(); }
    }

    GridView {
        id: cards
        objectName: "taskCards"
        anchors.fill: parent
        anchors.bottomMargin: closeAll.visible ? closeAll.height + 10 : 0
        clip: true
        model: Shell.tasks
        cellWidth: Math.floor(width / root.columns)
        cellHeight: Math.floor(Math.min(cellWidth * 1.08, height / 2))
        boundsBehavior: Flickable.StopAtBounds
        highlightFollowsCurrentItem: false
        keyNavigationEnabled: false
        // cards closing slide away; the others close up
        displaced: Transition { NumberAnimation { properties: "x,y"; duration: Shell.motion ? Theme.duration : 0; easing.type: Easing.OutCubic } }

        delegate: Item {
            id: cell
            required property string modelData
            required property int index
            readonly property bool external: modelData.startsWith("window:")
            readonly property bool selected: index === cards.currentIndex
            readonly property var info: { Shell.windowTasks; return Shell.windowInfo(modelData); }
            readonly property var entry: { Shell.windowTasks; Shell.language; return Shell.taskEntry(modelData); }
            readonly property string title: { Shell.windowTasks; Shell.language; return Shell.taskName(modelData); }
            readonly property string previewUrl: { root.previewRevision; return Shell.windowPreview(modelData); }
            property bool closing: false
            width: cards.cellWidth
            height: cards.cellHeight

            Item {
                id: card
                objectName: "taskCard-" + cell.index
                x: root.gap / 2 + swipe.offset
                y: root.gap / 2
                width: cell.width - root.gap
                height: cell.height - root.gap
                opacity: 1 - Math.min(0.85, Math.abs(swipe.offset) / width)

                Rectangle { anchors.fill: parent; anchors.margins: 2; color: Theme.bg }
                PanelFrame {
                    anchors.fill: parent
                    role: cell.selected ? "focus" : "panel"
                    ink: cell.selected ? Theme.accent : Theme.line
                    fill: "transparent"
                }

                // the head: the program's icon and name
                RowLayout {
                    id: head
                    x: 10; y: 8
                    width: parent.width - 20
                    height: 26
                    spacing: 7
                    AppIcon {
                        entry: cell.entry
                        color: cell.selected ? Theme.accent : Theme.ink
                        Layout.preferredWidth: 20; Layout.preferredHeight: 20
                    }
                    TypeText {
                        Layout.fillWidth: true
                        text: cell.external ? (cell.entry.name || cell.title) : cell.title
                        elide: Text.ElideRight
                        font.family: Theme.display
                        font.weight: Font.DemiBold
                        color: cell.info.urgent ? Theme.danger : Theme.ink
                    }
                }

                // the view: the last picture, or what the section holds
                Item {
                    id: view
                    x: 8
                    y: head.y + head.height + 6
                    width: parent.width - 16
                    height: parent.height - y - (caption.visible ? caption.height + 8 : 8)
                    clip: true
                    Rectangle { anchors.fill: parent; color: Theme.surface; opacity: 0.6 }
                    Image {
                        id: snapshot
                        objectName: "windowSnapshot"
                        anchors.fill: parent
                        source: cell.external ? cell.previewUrl : ""
                        fillMode: Image.PreserveAspectCrop
                        verticalAlignment: Image.AlignTop
                        cache: false
                        asynchronous: false   // already decoded in memory
                        visible: status === Image.Ready
                    }
                    // no picture yet: the program's icon, large
                    AppIcon {
                        visible: cell.external && snapshot.status !== Image.Ready
                        anchors.centerIn: parent
                        width: 44; height: 44
                        entry: cell.entry
                        color: Theme.muted
                    }
                    TypeText {
                        visible: !cell.external
                        anchors.fill: parent
                        anchors.margins: 6
                        text: {
                            switch (cell.modelData) {
                            case "notes": return Shell.note.length ? Shell.note : Theme.text("notePlaceholder");
                            case "files": return Shell.filePath + "\n" + Shell.files.slice(0, 7).map((f) => (f.directory ? "/ " : "  ") + f.name).join("\n");
                            case "phone": return Shell.history.callLog.count + " · " + Shell.taskDetail("phone");
                            case "messages": return Shell.taskDetail("messages");
                            case "system": return Shell.systemInfo.slice(0, 4).map((r) => r.label + "\n" + r.value).join("\n\n");
                            default: return Shell.taskDetail(cell.modelData);
                            }
                        }
                        verticalAlignment: Text.AlignTop
                        color: Theme.muted
                        font.family: Theme.mono
                        font.pixelSize: Theme.small
                        wrapMode: Text.Wrap
                        elide: Text.ElideRight
                        maximumLineCount: Math.max(2, Math.floor(height / (Theme.small * 1.3)))
                        lineHeight: 1.3
                    }
                }
                // a window's title when it says more than the program's name
                TypeText {
                    id: caption
                    visible: cell.external && cell.title.length > 0 && cell.title !== cell.entry.name
                    x: 10
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 6
                    width: parent.width - 20
                    text: cell.title
                    elide: Text.ElideRight
                    color: Theme.muted
                    font.family: Theme.mono
                    font.pixelSize: Theme.small
                }
            }

            // a swipe sideways closes: past a third of the card it goes, else it comes back
            DragHandler {
                id: swipe
                property real offset: 0
                target: null
                xAxis.enabled: true
                yAxis.enabled: false
                onTranslationChanged: if (active) offset = translation.x
                onActiveChanged: if (!active) {
                    if (Math.abs(offset) > card.width / 3) {
                        cell.closing = true;
                        away.to = offset > 0 ? cell.width : -cell.width;
                        away.start();
                    } else back.start();
                }
            }
            NumberAnimation { id: back; target: swipe; property: "offset"; to: 0; duration: Shell.motion ? 160 : 0; easing.type: Easing.OutCubic }
            SequentialAnimation {
                id: away
                property alias to: slide.to
                NumberAnimation { id: slide; target: swipe; property: "offset"; duration: Shell.motion ? 140 : 0; easing.type: Easing.InCubic }
                ScriptAction { script: { Shell.closeTask(cell.modelData); refuse.restart(); } }
            }
            // a window may stay (a save dialog): the card comes back
            Timer { id: refuse; interval: 1200; onTriggered: if (cell.closing) { cell.closing = false; back.start(); } }

            Accessible.role: Accessible.Button
            Accessible.name: cell.external ? (cell.entry.name || cell.title) : cell.title
            Accessible.description: String(index + 1) + " / " + String(cards.count)
            Accessible.onPressAction: Shell.openTask(modelData)
            TapHandler {
                onTapped: Shell.openTask(cell.modelData)
                onLongPressed: { Shell.overviewIndex = cell.index; root.taskContext(cell.modelData); }
            }
        }
    }

    ControlButton {
        id: closeAll
        objectName: "closeAllTasks"
        visible: cards.count > 1
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        text: Theme.text("closeAllTasks")
        onClicked: Shell.closeAllTasks()
    }

    Column {
        visible: cards.count === 0
        anchors.centerIn: parent
        width: parent.width - 50
        spacing: 12
        TypeText {
            text: Theme.text("noTasks")
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            color: Theme.accent
        }
        TypeText {
            text: Theme.text("emptyTasks")
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: Theme.muted
        }
    }
}
