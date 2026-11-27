import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// CLOCK: alarms, a timer, a stopwatch. Alarms are Titan's (~/.config/titan/alarms.toml), rung by
// the shell (Shell.alarms); the stopwatch lives here only. 1 2 3 switch the sections, N adds an
// alarm; in the editor the time is typed: 730, 7:30.
FocusScope {
    id: root
    objectName: "clockPage"
    readonly property var clock: Shell.alarms
    property int section: 0
    property string editing: ""               // the id in the editor, "new" for a new one
    readonly property bool modalOpen: editing.length > 0
    readonly property var dayNames: Theme.text("weekdaysShort").split(",")
    property double now: Date.now()
    Timer {
        // Keep the existing timer/stopwatch precision, but only tick the visible readout.
        // Alarms display minutes; elapsed time still comes from the wall clock on return.
        interval: root.section === 0 ? root.nextMinuteChange() : 250
        repeat: true
        triggeredOnStart: true
        running: root.visible && root.Window.window && root.Window.window.visible
                 && root.Window.window.visibility !== Window.Minimized
                 && ((root.section === 0 && root.clock.alarms.length > 0)
                     || (root.section === 1 && root.clock.timerEnds > 0)
                     || (root.section === 2 && stopwatch.started > 0))
        onTriggered: root.now = Date.now()
    }
    Connections {
        target: root.clock
        function onChanged() { root.now = Date.now(); }
    }

    function nextMinuteChange() {
        // Snoozed alarms can end between wall-clock minutes. Wake at the next actual
        // change of an "in N minutes" label, including those off-minute deadlines.
        let delay = 60000;
        for (const alarm of clock.alarms) {
            const left = alarm.next - now;
            if (alarm.enabled && left > 0) delay = Math.min(delay, left % 60000 || 60000);
        }
        return Math.max(1, Math.ceil(delay));
    }

    function pad(n) { return String(n).padStart(2, "0"); }
    function span(ms) {
        const s = Math.max(0, Math.round(ms / 1000));
        const h = Math.floor(s / 3600), m = Math.floor(s % 3600 / 60), sec = s % 60;
        return (h ? h + ":" + pad(m) : String(m)) + ":" + pad(sec);
    }
    function until(ms) {
        const m = Math.max(0, Math.ceil((ms - root.now) / 60000));
        const h = Math.floor(m / 60);
        return h ? Theme.text("inHoursMinutes").replace("%1", h).replace("%2", m % 60) : Theme.text("inMinutes").replace("%1", m);
    }
    function daysText(days) {
        if (!days || !days.length) return Theme.text("alarmOnce");
        if (days.length === 7) return Theme.text("alarmEveryDay");
        if (days.length === 5 && days.every((d, i) => d === i)) return Theme.text("alarmWeekdays");
        return days.map(d => root.dayNames[d]).join(" ");
    }

    Keys.onPressed: event => {
        if (root.modalOpen) return;
        if (event.key >= Qt.Key_1 && event.key <= Qt.Key_3) { section = event.key - Qt.Key_1; event.accepted = true; }
        else if (event.key === Qt.Key_N && section === 0) { editor.open(""); event.accepted = true; }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        // the sections, as the home channels
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Repeater {
                model: ["alarmsTab", "timerTab", "stopwatchTab"]
                delegate: ControlButton {
                    required property string modelData
                    required property int index
                    objectName: "clock-" + modelData
                    text: (Shell.vocabulary === "field" ? "0" + (index + 1) + " " : "") + Theme.heading(Theme.text(modelData))
                    selected: root.section === index
                    Layout.fillWidth: true
                    onClicked: root.section = index
                }
            }
        }

        StackLayout {
            id: pages
            currentIndex: root.section
            Layout.fillWidth: true
            Layout.fillHeight: true
            onCurrentIndexChanged: sectionTear.enter()
            Glitch { id: sectionTear; target: pages; duration: 300 }

            // ── alarms ─────────────────────────────────────────────────────
            ColumnLayout {
                spacing: 8
                RowLayout {
                    Layout.fillWidth: true
                    SectionLabel {
                        text: Theme.heading(Theme.text("alarmsTab"))
                        detail: root.clock.next ? Theme.text("nextAlarm") + " " + root.until(root.clock.next) : Theme.text("noAlarms")
                        Layout.fillWidth: true
                    }
                    ControlButton { objectName: "addAlarm"; text: "+ " + Theme.text("newAlarm"); onClicked: editor.open("") }
                }
                ListView {
                    id: list
                    objectName: "alarmList"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 6
                    model: root.clock.alarms
                    delegate: Item {
                        id: row
                        required property var modelData
                        required property int index
                        width: ListView.view.width
                        height: 74
                        opacity: modelData.enabled ? 1 : 0.5
                        PanelFrame {
                            anchors.fill: parent
                            role: modelData.enabled ? "focus" : "panel"
                            ink: modelData.enabled ? Theme.accent : Theme.line
                            fill: Theme.surface
                        }
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 14
                            anchors.rightMargin: 8
                            spacing: 12
                            TypeText {
                                text: row.modelData.time
                                font.family: Theme.display; font.weight: Font.Bold
                                font.pixelSize: Theme.title * 1.6
                                color: row.modelData.enabled ? Theme.accent : Theme.muted
                            }
                            ColumnLayout {
                                spacing: 0
                                Layout.fillWidth: true
                                TypeText { text: row.modelData.label || Theme.text("alarm"); font.family: Theme.display; elide: Text.ElideRight; Layout.fillWidth: true }
                                TypeText {
                                    text: root.daysText(row.modelData.days)
                                          + (row.modelData.enabled && row.modelData.next ? "  ·  " + root.until(row.modelData.next) : "")
                                          + (row.modelData.snoozed ? "  ·  " + Theme.text("snoozed") : "")
                                    font.family: Theme.mono; font.pixelSize: Theme.small; color: Theme.muted
                                    elide: Text.ElideRight; Layout.fillWidth: true
                                }
                            }
                            ControlButton {
                                objectName: "alarmToggle-" + row.index
                                Layout.preferredWidth: 64
                                text: Theme.text(row.modelData.enabled ? "on" : "off")
                                selected: row.modelData.enabled
                                onClicked: root.clock.updateAlarm(row.modelData.id, {enabled: !row.modelData.enabled})
                            }
                        }
                        TapHandler { onTapped: editor.open(row.modelData.id) }
                        Accessible.role: Accessible.ListItem
                        Accessible.name: (row.modelData.label || Theme.text("alarm")) + " " + (row.modelData.time || "")
                        Accessible.description: root.daysText(row.modelData.days)
                        Accessible.onPressAction: editor.open(row.modelData.id)
                    }
                }
                TypeText {
                    visible: !root.clock.alarms.length
                    text: Theme.text("noAlarmsHint")
                    color: Theme.muted; font.family: Theme.mono
                    wrapMode: Text.Wrap; Layout.fillWidth: true
                }
            }

            // ── timer ──────────────────────────────────────────────────────
            ColumnLayout {
                id: timerPage
                spacing: 10
                readonly property bool runningTimer: root.clock.timerEnds > 0
                readonly property bool pausedTimer: root.clock.timerLeft > 0
                TypeText {
                    objectName: "timerReadout"
                    Layout.alignment: Qt.AlignHCenter
                    Layout.topMargin: 10
                    text: timerPage.runningTimer ? root.span(root.clock.timerEnds - root.now)
                          : timerPage.pausedTimer ? root.span(root.clock.timerLeft * 1000) : "0:00"
                    font.family: Theme.display; font.weight: Font.Bold
                    font.pixelSize: Theme.title * 3.2
                    color: timerPage.runningTimer ? Theme.accent : Theme.ink
                }
                GridLayout {
                    visible: !timerPage.runningTimer && !timerPage.pausedTimer
                    columns: 3
                    rowSpacing: 6; columnSpacing: 6
                    Layout.fillWidth: true
                    Repeater {
                        model: [1, 3, 5, 10, 15, 30]
                        delegate: ControlButton {
                            required property int modelData
                            text: modelData + " " + Theme.text("minutesShort")
                            Layout.fillWidth: true
                            onClicked: root.clock.startTimer(modelData * 60)
                        }
                    }
                }
                RowLayout {
                    visible: !timerPage.runningTimer && !timerPage.pausedTimer
                    Layout.fillWidth: true
                    SettingInput {
                        id: timerInput
                        objectName: "timerInput"
                        placeholderText: Theme.text("timerHint")
                        Layout.fillWidth: true
                        onAccepted: startTyped()
                        function startTyped() {
                            // "5" minutes, "1:30" minutes:seconds, "1:05:00" hours
                            const parts = text.trim().split(":").map(x => parseInt(x, 10));
                            if (!parts.length || parts.some(isNaN)) return;
                            const s = parts.length === 1 ? parts[0] * 60 : parts.length === 2 ? parts[0] * 60 + parts[1] : parts[0] * 3600 + parts[1] * 60 + parts[2];
                            if (s > 0) { root.clock.startTimer(s); text = ""; }
                        }
                    }
                    ControlButton { text: Theme.text("start"); onClicked: timerInput.startTyped() }
                }
                RowLayout {
                    visible: timerPage.runningTimer || timerPage.pausedTimer
                    Layout.fillWidth: true
                    ControlButton {
                        text: timerPage.runningTimer ? Theme.text("pause") : Theme.text("resume")
                        Layout.fillWidth: true
                        onClicked: timerPage.runningTimer ? root.clock.pauseTimer() : root.clock.resumeTimer()
                    }
                    ControlButton { text: Theme.text("cancel"); destructive: true; Layout.fillWidth: true; onClicked: root.clock.cancelTimer() }
                }
                Item { Layout.fillHeight: true }
            }

            // ── stopwatch: here only, it keeps counting while you are elsewhere ──
            ColumnLayout {
                id: stopwatch
                objectName: "stopwatch"
                spacing: 10
                property double started: 0       // ms, 0: stopped
                property double kept: 0          // ms counted before the last start
                property var laps: []
                readonly property double elapsed: kept + (started ? root.now - started : 0)
                function precise(ms) { return root.span(ms) + "." + String(Math.floor(ms % 1000 / 10)).padStart(2, "0"); }
                TypeText {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.topMargin: 10
                    text: stopwatch.precise(stopwatch.elapsed)
                    font.family: Theme.display; font.weight: Font.Bold
                    font.pixelSize: Theme.title * 3.2
                    color: stopwatch.started ? Theme.accent : Theme.ink
                }
                RowLayout {
                    Layout.fillWidth: true
                    ControlButton {
                        text: stopwatch.started ? Theme.text("pause") : Theme.text("start")
                        selected: stopwatch.started > 0
                        Layout.fillWidth: true
                        onClicked: {
                            if (stopwatch.started) { stopwatch.kept += Date.now() - stopwatch.started; stopwatch.started = 0; }
                            else stopwatch.started = Date.now();
                        }
                    }
                    ControlButton {
                        text: stopwatch.started ? Theme.text("lap") : Theme.text("reset")
                        Layout.fillWidth: true
                        enabled: stopwatch.elapsed > 0
                        onClicked: {
                            if (stopwatch.started) stopwatch.laps = [stopwatch.elapsed].concat(stopwatch.laps);
                            else { stopwatch.kept = 0; stopwatch.laps = []; }
                        }
                    }
                }
                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    model: stopwatch.laps
                    delegate: TypeText {
                        required property var modelData
                        required property int index
                        text: String(stopwatch.laps.length - index).padStart(2, "0") + "   " + stopwatch.precise(modelData)
                        font.family: Theme.mono; color: index === 0 ? Theme.accent : Theme.ink
                    }
                }
            }
        }
    }

    // the editor: a typed time, the days, a label, vibration; delete
    GlitchPopup {
        id: editor
        objectName: "alarmEditor"
        property var alarm: ({})
        property var days: []
        function open(id) {
            alarm = id ? (root.clock.alarms.find(a => a.id === id) || {}) : {};
            root.editing = id || "new";
            timeField.text = alarm.time || "";
            labelField.text = alarm.label || "";
            days = (alarm.days || []).slice();
            vibrateBox.checked = alarm.vibrate !== false;
            visible = true;
            timeField.forceActiveFocus();
        }
        onClosed: root.editing = ""
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(560, root.width)
        modal: true
        focus: true
        padding: 16
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: PanelFrame { ink: Theme.accent; fill: Theme.bg }
        function save() {
            const fields = {time: timeField.text, days: days, label: labelField.text, vibrate: vibrateBox.checked};
            if (root.editing === "new") {
                const id = root.clock.addAlarm(fields.time, fields.days, fields.label);
                if (!id) { timeField.forceActiveFocus(); return; }
                root.clock.updateAlarm(id, {vibrate: fields.vibrate});
            } else if (!root.clock.updateAlarm(root.editing, fields)) { timeField.forceActiveFocus(); return; }
            close();
        }
        ColumnLayout {
            width: parent.width
            spacing: 10
            SectionLabel { text: root.editing === "new" ? Theme.text("newAlarm") : Theme.text("alarm"); Layout.fillWidth: true }
            SettingInput {
                id: timeField
                objectName: "alarmTime"
                placeholderText: "07:30"
                font.pixelSize: Theme.title * 1.5
                inputMethodHints: Qt.ImhPreferNumbers
                Layout.fillWidth: true
                onAccepted: editor.save()
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                Repeater {
                    model: 7
                    delegate: ControlButton {
                        required property int index
                        text: root.dayNames[index]
                        selected: editor.days.includes(index)
                        Layout.fillWidth: true
                        onClicked: editor.days = selected ? editor.days.filter(d => d !== index) : editor.days.concat([index]).sort()
                    }
                }
            }
            SettingInput { id: labelField; placeholderText: Theme.text("alarmLabel"); Layout.fillWidth: true; onAccepted: editor.save() }
            ControlButton {
                id: vibrateBox
                checkable: true
                checked: true
                text: Theme.text("vibrate") + (checked ? " · ON" : " · OFF")
                selected: checked
            }
            RowLayout {
                Layout.fillWidth: true
                ControlButton {
                    visible: root.editing !== "new"
                    text: Theme.text("delete"); destructive: true
                    onClicked: { root.clock.removeAlarm(root.editing); editor.close(); }
                }
                Item { Layout.fillWidth: true }
                ControlButton { text: Theme.text("cancel"); onClicked: editor.close() }
                ControlButton { objectName: "alarmSave"; text: Theme.text("save"); selected: true; onClicked: editor.save() }
            }
        }
    }
}
