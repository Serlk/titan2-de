import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The deck's home: four channels under tabs (main, system, programs, log), the dock of
// favorites at the bottom, and search that appears as soon as one types.
FocusScope {
    id: root

    readonly property var channels: ["main", "system", "programs", "log"]
    property int channel: Shell.page === "apps" ? 2 : 0
    // the search shows while there is a query, a word being composed by the keyboard included
    // (its preedit is not text yet, but it is typing all the same)
    // the line shows while there is a query (the preedit included, see typed()), while it was
    // called up, and while it has the focus: the keyboard re-composes typed letters into its word
    // (the field is empty for a moment) — hiding it then would leave the input method on a
    // field nobody sees. It goes with ◁, ✕ or a page change (closeSearch / an outside clear).
    property bool searching: Shell.query.length > 0 || searchOpened || search.activeFocus
    property bool searchOpened: false     // called up empty (long □, Ctrl+K): shown before the first letter
    function closeSearch() { searchOpened = false; Shell.query = ""; if (search.activeFocus) leaveSearch(); }
    property bool clearing: false
    // the line hidden: it must not keep the focus, or the input method stays on (the keyboard
    // bar with it) and the next letters go into a field nobody sees
    // the scope itself takes the focus (forceActiveFocus on a FocusScope alone would hand it
    // straight back to the line, its focused child)
    function leaveSearch() { search.focus = false; root.forceActiveFocus(); }
    Connections {
        target: Shell
        function onSearchChanged() {
            if (Shell.query === search.text + search.preeditText) return;
            if (!Shell.query.length) {          // cleared from outside: ◁, a page change
                root.clearing = true;           // the leftover composition must not refill it
                root.searchOpened = false;
                Qt.inputMethod.reset();
                if (search.activeFocus) root.leaveSearch();
                search.text = "";
                root.clearing = false;
            } else search.text = Shell.query;
        }
    }
    property int selection: 0
    readonly property var pinned: Shell.favorites
    readonly property var weather: Shell.weather.current

    signal taskContext(string id)

    function focusSearch() { searchOpened = true; search.forceActiveFocus(); }
    function show(index) {
        channel = Math.max(0, Math.min(channels.length - 1, index));
    }
    function activate() {
        if (searching) Shell.launchResult(selection);
    }
    function move(delta) {
        if (!searching) return;
        selection = Math.max(0, Math.min(Shell.results.length - 1, selection + delta));
        results.positionViewAtIndex(selection, ListView.Contain);
    }

    Keys.onPressed: (event) => {
        if (searching && event.key === Qt.Key_Down) { move(1); event.accepted = true; }
        else if (searching && event.key === Qt.Key_Up) { move(-1); event.accepted = true; }
        else if (!searching && event.key === Qt.Key_Right) { show(channel + 1); event.accepted = true; }
        else if (!searching && event.key === Qt.Key_Left) { show(channel - 1); event.accepted = true; }
        else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) { activate(); event.accepted = true; }
        else if (event.text.length && event.text.trim().length && !(event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier))) {
            // typing anywhere on home is a search: the line appears with the first letter
            search.text += event.text;
            selection = 0;
            search.forceActiveFocus();
            search.cursorPosition = search.length;
            event.accepted = true;
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        // channel tabs, drawn as the masthead of the other pages
        Row {
            id: tabs
            objectName: "channelTabs"
            visible: !root.searching
            Layout.fillWidth: true
            Layout.preferredHeight: 30
            spacing: 4
            Repeater {
                model: root.channels
                delegate: Item {
                    required property string modelData
                    required property int index
                    readonly property bool current: root.channel === index
                    objectName: "channel-" + modelData
                    Accessible.role: Accessible.PageTab
                    Accessible.name: Theme.text("channel_" + modelData)
                    Accessible.selected: current
                    Accessible.onPressAction: root.show(index)
                    width: (tabs.width - 12) / 4
                    height: 30
                    PanelFrame {
                        anchors.fill: parent
                        role: current ? "focus" : "panel"
                        ink: current ? Theme.accent : Theme.line
                        fill: current ? Theme.selected : "transparent"
                    }
                    TypeText {
                        anchors.centerIn: parent
                        width: parent.width - 8
                        horizontalAlignment: Text.AlignHCenter
                        text: (Shell.vocabulary === "field" ? String(index + 1).padStart(2, "0") + " " : "") + Theme.heading(Theme.text("channel_" + modelData))
                        color: current ? Theme.selectionInk : Theme.muted
                        font.family: Theme.display
                        font.pixelSize: Theme.small
                        font.weight: current ? Font.Bold : Font.Normal
                        elide: Text.ElideRight
                    }
                    TapHandler { onTapped: root.show(index) }
                }
            }
        }

        // search: only while typing
        Item {
            visible: root.searching
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.touchTarget
            TypeText { text: ">"; color: Theme.accent; font.family: Theme.mono; anchors.verticalCenter: parent.verticalCenter; x: 5 }
            TextField {
                id: search
                objectName: "homeSearch"
                anchors.left: parent.left
                anchors.leftMargin: 24
                anchors.right: clearSearch.left
                height: parent.height
                color: Theme.ink
                font.family: Theme.mono
                font.pixelSize: Theme.normal
                selectByMouse: true
                leftPadding: 0
                // the query is what is typed, the word in composition included
                function typed() {
                    if (root.clearing) return;
                    Shell.query = text + (activeFocus ? preeditText : "");
                    root.selection = 0;
                }
                onTextChanged: typed()
                onPreeditTextChanged: typed()
                Keys.onDownPressed: root.move(1)
                Keys.onUpPressed: root.move(-1)
                onAccepted: root.activate()
                Accessible.name: Theme.text("search")
                background: Item {}
            }
            IconButton {
                id: clearSearch
                objectName: "clearHomeSearch"
                anchors.right: parent.right
                width: Theme.touchTarget
                glyph: "close"
                text: Theme.text("clearSearch")
                onClicked: root.closeSearch()
            }
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.accent }
        }
        ListView {
            id: results
            objectName: "homeResults"
            onVisibleChanged: if (visible) resultsTear.enter()
            Glitch { id: resultsTear; target: results; duration: 260 }
            visible: root.searching
            Layout.fillWidth: true
            Layout.fillHeight: true
            model: root.searching ? Shell.results : []
            clip: true
            spacing: 2
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            TypeText { anchors.centerIn: parent; visible: results.count === 0; text: Theme.text("noResults"); color: Theme.muted }
            delegate: Item {
                required property var modelData
                required property int index
                readonly property bool current: root.selection === index
                Accessible.role: Accessible.ListItem
                Accessible.name: modelData.name
                Accessible.description: modelData.detail || ""
                Accessible.selected: current
                Accessible.onPressAction: { root.selection = index; Shell.launchResult(index); }
                width: results.width
                height: 48
                PanelFrame { anchors.fill: parent; role: "focus"; visible: current; ink: Theme.accent; fill: Theme.selected }
                // a command (a sum, a timer, wifi off …): an accent bar, the action reads first
                Rectangle { visible: modelData.kind === "command" && !current; width: 3; height: parent.height - 8; anchors.verticalCenter: parent.verticalCenter; color: Theme.accent }
                AppIcon { x: 10; anchors.verticalCenter: parent.verticalCenter; entry: modelData; color: current ? Theme.selectionInk : Theme.accent }
                Column {
                    x: 48
                    width: parent.width - 60
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 2
                    TypeText { width: parent.width; text: modelData.name; font.family: Theme.display; font.weight: Font.DemiBold; color: current ? Theme.selectionInk : Theme.ink; elide: Text.ElideRight }
                    TypeText { width: parent.width; text: modelData.detail || ""; font.pixelSize: Theme.small; color: current ? Theme.selectionInk : Theme.muted; elide: Text.ElideRight }
                }
                TapHandler {
                    onTapped: { root.selection = index; Shell.launchResult(index); }
                    // a program: open, a new window, one or many windows (AppMenu)
                    onLongPressed: if (String(modelData.id).startsWith("desktop:")) { root.selection = index; appMenu.show(modelData.id); }
                }
            }
        }

        // the channels, side by side: swipe or tap a tab
        ListView {
            id: pages
            objectName: "channels"
            visible: !root.searching
            Layout.fillWidth: true
            Layout.fillHeight: true
            orientation: ListView.Horizontal
            snapMode: ListView.SnapOneItem
            highlightRangeMode: ListView.StrictlyEnforceRange
            highlightMoveDuration: 0         // channels cut over with a tear, no scrolling
            boundsBehavior: Flickable.StopAtBounds
            clip: true
            model: root.channels
            currentIndex: root.channel
            onCurrentIndexChanged: {
                if (root.channel !== currentIndex) root.channel = currentIndex;
                channelTear.enter();
            }
            Glitch { id: channelTear; target: pages; duration: 320 }
            delegate: Loader {
                required property string modelData
                required property int index
                width: pages.width
                height: pages.height
                sourceComponent: modelData === "main" ? mainChannel : modelData === "system" ? systemChannel
                               : modelData === "programs" ? programsChannel : logChannel
            }
        }

        // the dock: six favorites, always at hand (hold: change the slot)
        Row {
            id: favoriteGrid
            objectName: "favoriteGrid"
            readonly property int columns: 6
            visible: !root.searching
            Layout.fillWidth: true
            Layout.preferredHeight: 58
            spacing: 4
            Repeater {
                model: root.pinned
                delegate: Item {
                    required property var modelData
                    required property int index
                    objectName: "favorite-" + index
                    width: (favoriteGrid.width - 5 * favoriteGrid.spacing) / 6
                    height: 58
                    Accessible.role: Accessible.Button
                    Accessible.name: modelData.name
                    Accessible.onPressAction: Shell.launchFavorite(index)
                    PanelFrame { anchors.fill: parent; role: "panel"; ink: dockTap.pressed ? Theme.accent : Theme.line; fill: Theme.surface }
                    AppIcon {
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: 6
                        width: 26; height: 26
                        entry: modelData
                        color: modelData.available ? (dockTap.pressed ? Theme.accent : Theme.ink) : Theme.muted
                    }
                    TypeText {
                        width: parent.width - 8
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: 36
                        horizontalAlignment: Text.AlignHCenter
                        text: modelData.name
                        font.pixelSize: 9 * Theme.scale
                        color: Theme.muted
                        elide: Text.ElideRight
                    }
                    TapHandler {
                        id: dockTap
                        onTapped: Shell.launchFavorite(index)
                        onLongPressed: Shell.editFavorite(index)
                    }
                }
            }
        }
    }

    AppMenu { id: appMenu }

    // ---------------------------------------------------------------- 01 MAIN
    Component {
        id: mainChannel
        GridLayout {
            columns: 2
            columnSpacing: 10
            rowSpacing: 10

            HomeModule {
                objectName: "moduleClock"
                title: Theme.date(Shell.dateTime, "dddd")
                detail: Shell.power
                Layout.columnSpan: 2
                Layout.fillWidth: true
                Layout.preferredHeight: 150
                RowLayout {
                    anchors.fill: parent
                    spacing: 16
                    ColumnLayout {
                        spacing: 0
                        TypeText { text: Shell.clock; font.family: Theme.display; font.pixelSize: Theme.title * 3.4; font.weight: Font.Bold; color: Theme.accent }
                        TypeText { text: Theme.date(Shell.dateTime, "d MMMM yyyy"); font.family: Theme.mono; color: Theme.ink }
                        // the next alarm; a tap opens the clock
                        TypeText {
                            objectName: "nextAlarm"
                            Accessible.role: Accessible.Button
                            Accessible.name: Theme.text("nextAlarm") + " " + text
                            visible: Shell.alarms.next > 0
                            text: "◷ " + Qt.formatTime(new Date(Shell.alarms.next), "HH:mm")
                                  + (new Date(Shell.alarms.next).getDate() !== Shell.dateTime.getDate() ? " " + Theme.date(new Date(Shell.alarms.next), "ddd") : "")
                            font.family: Theme.mono; font.pixelSize: Theme.small; color: Theme.accent
                            TapHandler { onTapped: Shell.openTask("clock") }
                        }
                    }
                    Item { Layout.fillWidth: true }
                    // weather: the city's conditions now, today's range, wind
                    ColumnLayout {
                        objectName: "weather"
                        spacing: 2
                        Layout.alignment: Qt.AlignRight | Qt.AlignVCenter
                        RowLayout {
                            Layout.alignment: Qt.AlignRight
                            spacing: 10
                            Glyph { visible: root.weather.condition !== undefined; name: "wx-" + (root.weather.condition || "cloudy"); color: Theme.accent; scale: 1.6 }
                            TypeText {
                                text: root.weather.temperature !== undefined ? (root.weather.temperature > 0 ? "+" : "") + root.weather.temperature + "°" : "—"
                                font.family: Theme.display; font.pixelSize: Theme.title * 2.2; font.weight: Font.Bold
                            }
                        }
                        TypeText {
                            Layout.alignment: Qt.AlignRight
                            text: Shell.weather.city.length === 0 ? Theme.text("weatherSetCity")
                                  : root.weather.condition !== undefined ? Theme.text("wx_" + root.weather.condition) + " · " + root.weather.high + "° / " + root.weather.low + "°"
                                  : Theme.text(Shell.weather.error || "weatherLoading")
                            color: Shell.weather.city.length === 0 ? Theme.accent : Theme.muted
                            font.family: Theme.mono; font.pixelSize: Theme.small
                        }
                        TypeText {
                            Layout.alignment: Qt.AlignRight
                            visible: Shell.weather.city.length > 0
                            text: Shell.weather.city + (root.weather.wind !== undefined ? " · " + root.weather.wind + " " + Theme.text("metersPerSecond") : "")
                                  + (root.weather.updated ? " · " + root.weather.updated : "")
                            color: Theme.muted; font.family: Theme.mono; font.pixelSize: Theme.small
                        }
                    }
                }
                onActivated: if (Shell.weather.city.length === 0) Shell.openSettingsSection("locale")
            }

            HomeModule {
                objectName: "moduleCalls"
                title: Theme.text("phone")
                detail: Shell.history.missed ? String(Shell.history.missed).padStart(2, "0") : ""
                Layout.fillWidth: true
                Layout.preferredHeight: 96
                ColumnLayout {
                    anchors.fill: parent
                    spacing: 2
                    readonly property var last: Shell.history.callLog.count > 0 ? Shell.history.callLog.get(0) : null
                    TypeText {
                        text: Shell.history.missed ? Theme.text("missedCalls") + ": " + Shell.history.missed : Theme.text("noMissedCalls")
                        color: Shell.history.missed ? Theme.danger : Theme.muted
                        font.family: Theme.mono
                    }
                    TypeText {
                        visible: !!parent.last
                        text: parent.last ? (Shell.contacts.nameFor(parent.last.number) || parent.last.number) : ""
                        font.family: Theme.display; elide: Text.ElideRight; Layout.fillWidth: true
                    }
                }
                onActivated: Shell.openTask("phone")
            }
            HomeModule {
                objectName: "moduleMessages"
                title: Theme.text("messages")
                detail: Shell.history.unread ? String(Shell.history.unread).padStart(2, "0") : ""
                Layout.fillWidth: true
                Layout.preferredHeight: 96
                ColumnLayout {
                    anchors.fill: parent
                    spacing: 2
                    readonly property var last: Shell.history.threads.count > 0 ? Shell.history.threads.get(0) : null
                    TypeText {
                        text: parent.last ? (Shell.contacts.nameFor(parent.last.number) || parent.last.number) : Theme.text("noMessages")
                        color: parent.last ? (Shell.history.unread ? Theme.accent : Theme.ink) : Theme.muted
                        font.family: Theme.display; elide: Text.ElideRight; Layout.fillWidth: true
                    }
                    TypeText {
                        visible: !!parent.last
                        text: parent.last ? parent.last.text : ""
                        color: Theme.muted; font.pixelSize: Theme.small; elide: Text.ElideRight; Layout.fillWidth: true
                    }
                }
                onActivated: Shell.openTask("messages")
            }

            HomeModule {
                objectName: "moduleMedia"
                visible: Shell.media.title !== undefined
                title: Theme.text("item_media")
                detail: Shell.media.player || ""
                Layout.columnSpan: 2
                Layout.fillWidth: true
                Layout.preferredHeight: 92
                RowLayout {
                    anchors.fill: parent
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 1
                        TypeText { text: Shell.media.title || ""; font.family: Theme.display; elide: Text.ElideRight; Layout.fillWidth: true }
                        TypeText { text: Shell.media.artist || ""; color: Theme.muted; font.pixelSize: Theme.small; elide: Text.ElideRight; Layout.fillWidth: true }
                    }
                    ControlButton { text: "⏮"; onClicked: Shell.mediaAction("previous") }
                    ControlButton { text: Shell.media.playing ? "⏸" : "▶"; selected: true; onClicked: Shell.mediaAction("playpause") }
                    ControlButton { text: "⏭"; onClicked: Shell.mediaAction("next") }
                }
            }
            Item { Layout.columnSpan: 2; Layout.fillHeight: true }
        }
    }

    // ---------------------------------------------------------------- 02 SYSTEM
    Component {
        id: systemChannel
        SystemChannel { shown: Shell.page === "home" && root.channel === 1 && !root.searching }
    }

    // ---------------------------------------------------------------- 03 PROGRAMS
    Component {
        id: programsChannel
        GridView {
            id: grid
            objectName: "programs"
            clip: true
            readonly property int perRow: width > 560 ? 5 : 4
            cellWidth: width / perRow
            cellHeight: 108
            model: Shell.results.filter(r => r.id !== "apps")   // this channel is the catalog
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            delegate: Item {
                required property var modelData
                required property int index
                width: grid.cellWidth
                height: grid.cellHeight
                Accessible.role: Accessible.Button
                Accessible.name: modelData.name
                Accessible.onPressAction: Shell.launchApp(modelData.id)
                PanelFrame {
                    anchors.fill: parent
                    anchors.margins: 3
                    role: "panel"
                    ink: programTap.pressed ? Theme.accent : Theme.line
                    fill: Theme.surface
                }
                AppIcon {
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 14
                    width: 34; height: 34
                    entry: modelData
                    color: programTap.pressed ? Theme.accent : Theme.ink
                }
                TypeText {
                    width: parent.width - 12
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 56
                    horizontalAlignment: Text.AlignHCenter
                    text: modelData.name
                    font.pixelSize: Theme.small
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                }
                TapHandler {
                    id: programTap
                    onTapped: Shell.launchApp(modelData.id)
                    onLongPressed: appMenu.show(modelData.id)
                }
            }
        }
    }

    // ---------------------------------------------------------------- 04 LOG
    Component {
        id: logChannel
        JournalChannel {}
    }
}
