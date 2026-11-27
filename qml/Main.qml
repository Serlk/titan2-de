import FieldSignal 1.0
import QtQuick
import QtQuick.Controls
import QtQuick.Effects
import QtQuick.Layouts

ApplicationWindow {
    id: window
    // Diagnostic exports can be larger than the window's native-resolution cache.
    property bool captureInProgress: false

    readonly property bool modalOpen: authDialog.opened || trayMenu.opened || help.opened || powerMenu.opened || callScreen.opened || simPicker.opened || alarmScreen.opened || taskMenu.opened || fieldControls.opened || pairingDialog.opened || displayConfirmation.opened || (pageLoader.item && pageLoader.item.modalOpen === true)
    onModalOpenChanged: Shell.navigationBlocked = modalOpen

    function go(page) {
        Shell.page = page;
    }

    function back() {
        if (displayConfirmation.opened) { Shell.devices.confirmDisplay(false); return; }
        if (pairingDialog.opened) {
            Shell.devices.answerPairing(false);
            return;
        }
        if (fieldControls.opened) {
            fieldControls.close();
            return;
        }
        if (help.opened) {
            help.close();
            return ;
        }
        if (simPicker.opened) { simPicker.close(); return; }
        if (callScreen.opened) {                 // ◁ hides the call, never hangs up
            callScreen.close();
            return;
        }
        if (Shell.page === "messages" && pageLoader.item && pageLoader.item.back())
            return;
        if (Shell.page === "phone" && pageLoader.item && pageLoader.item.back && pageLoader.item.back())
            return;
        if (powerMenu.opened) {
            powerMenu.close();
            return;
        }
        if (taskMenu.opened) {
            taskMenu.close();
            return ;
        }
        if (Shell.page === "settings" && pageLoader.item && pageLoader.item.back())
            return;
        if ((Shell.page === "home" || Shell.page === "apps") && (Shell.query.length || (pageLoader.item && pageLoader.item.searching))) {
            if (pageLoader.item && pageLoader.item.closeSearch) pageLoader.item.closeSearch();
            else Shell.query = "";
            return ;
        }
        if (Shell.page === "tasks")
            Shell.leaveOverview();
        else
            Shell.page = "home";
    }

    objectName: "mainWindow"
    visible: true
    width: 640
    height: 640
    minimumWidth: 360
    minimumHeight: 360
    color: Theme.bg
    title: "Field / Signal — " + Theme.text(Shell.page) + (Shell.sessionMode ? "" : " · UI preview")
    // Popups are reparented to the window overlay, outside the scaled viewport.
    // Keep their text, hit targets and geometry on the same design grid.
    Overlay.overlay.transform: Scale {
        xScale: viewport.scale
        yScale: viewport.scale
    }
    onVisibilityChanged: (value) => {
        return Shell.setActive(value !== Window.Hidden && value !== Window.Minimized);
    }

    Shortcut {
        sequence: "F1"
        enabled: !window.modalOpen
        onActivated: window.go("home")
    }

    Shortcut {
        sequence: "F2"
        enabled: !window.modalOpen
        onActivated: window.go("tasks")
    }

    Shortcut {
        sequence: "F3"
        enabled: !window.modalOpen
        onActivated: window.go("settings")
    }

    Shortcut {
        sequence: "F4"
        autoRepeat: false
        enabled: !window.modalOpen || fieldControls.opened
        // the shade is the controls now (expanded); the popup only without one
        onActivated: Shell.shadeAvailable ? (Shell.shadeOpen ? Shell.shadeOpen = false : Shell.showFieldControls())
                                          : fieldControls.opened ? fieldControls.close() : fieldControls.open()
    }

    Shortcut {
        sequence: "F10"
        enabled: !window.modalOpen
        onActivated: help.open()
    }

    Shortcut {
        sequence: "Ctrl+K"
        enabled: !window.modalOpen
        onActivated: {
            Shell.page = "apps";
            pageLoader.item.focusSearch();
        }
    }

    Shortcut {
        sequence: "Escape"
        onActivated: window.back()
    }

    Shortcut {
        sequence: "Ctrl+Tab"
        enabled: !window.modalOpen
        onActivated: Shell.cycleTask(1)
    }

    Shortcut {
        sequence: "Ctrl+Shift+Tab"
        enabled: !window.modalOpen
        onActivated: Shell.cycleTask(-1)
    }

    Shortcut {
        sequence: "Ctrl+Shift+P"
        enabled: !window.modalOpen
        onActivated: Shell.editFavorite(Shell.favoriteSlot)
    }

    Instantiator {
        model: 6

        delegate: Shortcut {
            required property int index

            sequence: "Ctrl+" + (index + 1)
            autoRepeat: false
            enabled: !window.modalOpen
            onActivated: {
                if (Shell.page === "favorites")
                    Shell.favoriteSlot = index;
                else
                    Shell.launchFavorite(index);
            }
        }

    }

    // the design grid: a chosen width (720 / 576 / 480, the square Titan screen) or, with "auto",
    // the output's own width in logical pixels (any phone, tablet or monitor; 360…1024)
    readonly property bool autoGrid: Shell.logicalSize === 0
    readonly property int design: autoGrid ? Math.max(360, Math.min(1024, Math.round(window.width))) : Shell.logicalSize
    readonly property bool fillWindow: Shell.panelActive || autoGrid

    Item {
        id: viewport

        objectName: "viewport"
        width: window.design
        height: window.fillWindow ? window.design * window.height / window.width : window.design
        scale: window.fillWindow ? window.width / window.design : Math.min(window.width, window.height) / window.design
        anchors.centerIn: parent

        Rectangle {
            anchors.fill: parent
            color: Theme.bg
        }

        // the look's photo, already treated in its palette (src/wallpaper.cpp): a still image
        Image {
            objectName: "wallpaper"
            anchors.fill: parent
            visible: !!Shell.wallpaper.source && Shell.wallpaper.home !== false
            source: visible ? Shell.wallpaper.source : ""
            sourceSize: Qt.size(Math.ceil(width * viewport.scale * Screen.devicePixelRatio), Math.ceil(height * viewport.scale * Screen.devicePixelRatio))
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            cache: false
        }

        ShaderEffect {
            id: signal

            property color ink: Theme.accent
            property real time: 0
            property real activity: 0
            property real treatment: Theme.treatment
            property vector2d resolution: Qt.vector2d(width, height)

            anchors.fill: parent
            visible: Shell.texture
            opacity: Theme.textureLevel
            fragmentShader: "qrc:/shaders/signal.frag.qsb"

            SequentialAnimation {
                id: interference

                NumberAnimation {
                    target: signal
                    property: "activity"
                    from: 0.85
                    to: 0.28
                    duration: 60
                }

                NumberAnimation {
                    target: signal
                    property: "activity"
                    to: 0
                    duration: 160
                    easing.type: Easing.OutCubic
                }

            }

            // The flicker: the grain moves at ~8 Hz (the shader steps it at 9 Hz anyway) — always,
            // or (Shell.flicker "touch") only for a few seconds after input, so at rest the shell
            // sends no frames, the GPU suspends and niri composites nothing. Calm and night ops
            // keep it still.
            Timer {
                interval: 125
                repeat: true
                running: Shell.texture && Shell.motion && !Theme.quiet && (Shell.flicker === "always" || Shell.lively)
                         && window.visible && window.visibility !== Window.Minimized
                onTriggered: signal.time = (signal.time + interval / 1000) % 120
            }

        }

        PanelFrame {
            anchors.fill: parent
            anchors.margins: 4
            role: "bezel"
            ink: Theme.line
        }

        Column {
            id: layout

            // The animated signal is outside this layer: static controls and text are
            // reused until their content changes. Keep native pixel resolution at every
            // layout/display scale so caching does not soften the text.
            layer.enabled: Shell.texture && Shell.motion && !window.captureInProgress
            layer.textureSize: Qt.size(Math.ceil(width * viewport.scale * Screen.devicePixelRatio),
                                       Math.ceil(height * viewport.scale * Screen.devicePixelRatio))
            objectName: "shellContent"

            anchors.fill: parent
            anchors.margins: 12
            spacing: 8

            Item {
                id: statusBar
                objectName: "shellStatusBar"
                width: parent.width
                visible: !Shell.panelActive
                height: visible ? Theme.touchTarget + 6 : 0

                Column {
                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - statusActions.width - 8
                    spacing: 2

                    TypeText {
                        text: Shell.clock
                        width: parent.width
                        font.family: Theme.mono
                        font.pixelSize: Theme.normal
                        font.weight: Font.Bold
                    }
                    TypeText {
                        text: Shell.sessionMode ? "NIRI / " + Theme.text(Shell.compositorState) : Theme.text("localSession")
                        width: parent.width
                        font.family: Theme.mono
                        font.pixelSize: 8.5 * Theme.scale
                        color: Theme.muted
                    }
                }

                Row {
                    id: statusActions
                    anchors.right: parent.right
                    spacing: 4

                    ControlButton {
                        objectName: "openFieldControls"
                        text: Shell.power + " / " + Theme.text("deck")
                        Accessible.name: Theme.text("fieldControls") + " · " + Shell.power
                        ToolTip.visible: hovered
                        ToolTip.text: Theme.text("fieldControls") + " · F4"
                        onClicked: fieldControls.open()
                    }

                    Repeater {
                        model: ["home", "tasks", "settings"]
                        delegate: IconButton {
                            required property string modelData
                            objectName: "nav-" + modelData
                            glyph: modelData
                            text: Theme.text(modelData)
                            selected: Shell.page === modelData
                            onClicked: window.go(modelData)
                        }
                    }
                }

                PanelFrame {
                    anchors.bottom: parent.bottom
                    width: parent.width
                    height: 6
                    role: "rule"
                    ink: Theme.accent
                }
            }

            PanelFrame {
                id: masthead
                visible: Shell.page !== "home" && Shell.page !== "apps"
                width: parent.width
                height: visible ? 30 : 0
                role: "masthead"
                ink: Theme.accent

                TypeText {
                    anchors.left: parent.left
                    anchors.leftMargin: Shell.style === "hardline" ? 40 : 12
                    anchors.verticalCenter: parent.verticalCenter
                    text: Theme.heading(Shell.page === "home" ? Theme.text("field") : Theme.text(Shell.page))
                    font.family: Theme.display
                    font.pixelSize: Theme.title
                    font.weight: Font.Bold
                    font.letterSpacing: Theme.headingSpacing + 1
                    color: Theme.ink
                }

                TypeText {
                    anchors.right: parent.right
                    anchors.rightMargin: 11
                    anchors.verticalCenter: parent.verticalCenter
                    text: Shell.page === "tasks" ? String(Shell.tasks.length).padStart(2, "0") : Theme.text("mastheadTag")
                    color: Theme.muted
                    font.family: Theme.mono
                    font.pixelSize: Theme.small
                }

            }

            Loader {
                id: pageLoader

                width: parent.width
                height: parent.height - statusBar.height - masthead.height - layout.spacing * ((statusBar.visible ? 1 : 0) + (masthead.visible ? 1 : 0))
                source: {
                    switch (Shell.page) {
                    case "tasks":
                        return "Overview.qml";
                    case "settings":
                        return "Settings.qml";
                    case "favorites":
                        return "Favorites.qml";
                    case "notes":
                        return "Notes.qml";
                    case "files":
                        return "Files.qml";
                    case "system":
                        return "System.qml";
                    case "phone":
                        return "Phone.qml";
                    case "messages":
                        return "Messages.qml";
                    case "clock":
                        return "Clock.qml";
                    default:
                        return "Home.qml";
                    }
                }
                onLoaded: {
                    if (Shell.page === "favorites")
                        item.focusSearch();
                    else
                        item.forceActiveFocus();
                }
            }

        }

        Connections {
            function onPageChanged() {
                if (Shell.motion && Shell.texture && !Theme.quiet)
                    interference.restart();

                pageAnimation.restart();
            }

            target: Shell
        }

        // a page arrives as a torn signal that settles, not a fade
        Glitch {
            id: pageAnimation
            target: pageLoader
            duration: 360
            function restart() { enter(); }
        }

        PanelFrame {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 12
            height: toastText.implicitHeight + 24
            visible: Shell.message.length > 0
            fill: Theme.surface
            ink: Theme.accent
            z: 20

            TypeText {
                id: toastText

                anchors.fill: parent
                anchors.margins: 12
                wrapMode: Text.Wrap
                text: Shell.message
                font.pixelSize: Theme.small
            }

            TapHandler {
                onTapped: Shell.dismissMessage()
            }

        }

    }

    // the first start: the welcome guide over the whole shell until it is finished
    Loader {
        parent: viewport
        anchors.fill: parent
        z: 50
        active: Shell.firstRun
        sourceComponent: Welcome {}
        onLoaded: item.forceActiveFocus()
    }

    DisplayConfirmation {
        id: displayConfirmation
        parent: viewport
    }

    // a tray icon's menu (held in the panel): the application's own entries
    GlitchPopup {
        id: trayMenu
        objectName: "trayMenu"
        property string key: ""
        property var entries: []
        parent: viewport
        anchors.centerIn: parent
        width: Math.min(360, viewport.width - 30)
        height: Math.min(viewport.height - 40, trayColumn.implicitHeight + padding * 2)
        modal: true
        focus: true
        padding: 14
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        ScrollView {
            anchors.fill: parent
            contentWidth: availableWidth
            clip: true
            Column {
                id: trayColumn
                width: parent.width
                spacing: 4
                TypeText { visible: !trayMenu.entries.length; text: Theme.text("trayNoMenu"); color: Theme.muted; width: parent.width; wrapMode: Text.Wrap }
                Repeater {
                    model: trayMenu.entries
                    delegate: Item {
                        required property var modelData
                        width: trayColumn.width
                        height: modelData.separator ? 9 : Theme.touchTarget
                        Rectangle { visible: modelData.separator; anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 1; color: Theme.line }
                        ControlButton {
                            visible: !modelData.separator
                            anchors.fill: parent
                            anchors.leftMargin: modelData.depth * 14
                            text: (modelData.toggle ? (modelData.checked ? "☑ " : "☐ ") : "") + modelData.label + (modelData.submenu ? "  ›" : "")
                            enabled: modelData.enabled && !modelData.submenu
                            onClicked: { Shell.trayMenuEvent(trayMenu.key, modelData.id); trayMenu.close(); }
                        }
                    }
                }
            }
        }
        background: PanelFrame { ink: Theme.accent; fill: Theme.bg }
    }
    Connections {
        target: Shell
        function onTrayMenuRequested(key) { trayMenu.key = key; trayMenu.entries = Shell.trayMenu(key); trayMenu.open(); }
    }

    // polkit asks for a password (an application, an update, a setting): the shell's own dialog
    GlitchPopup {
        id: authDialog
        event: true
        objectName: "authDialog"
        readonly property var agent: Shell.polkit
        parent: viewport
        anchors.centerIn: parent
        width: Math.min(440, viewport.width - 30)
        height: authColumn.implicitHeight + padding * 2
        modal: true
        focus: true
        padding: 18
        closePolicy: Popup.NoAutoClose
        visible: agent.active
        onOpened: secret.forceActiveFocus()
        Column {
            id: authColumn
            width: parent.width
            spacing: 10
            Row {
                spacing: 10
                Glyph { name: "lock"; color: Theme.accent }
                TypeText { text: Theme.heading(Theme.text("authTitle")); font.family: Theme.display; font.bold: true; font.letterSpacing: Theme.headingSpacing }
            }
            TypeText { text: authDialog.agent.message; width: parent.width; wrapMode: Text.Wrap }
            TypeText { text: Theme.text("authUser").arg(authDialog.agent.user); width: parent.width; color: Theme.muted; font.pixelSize: Theme.small }
            SettingInput {
                id: secret
                objectName: "authSecret"
                width: parent.width
                echoMode: authDialog.agent.echo ? TextInput.Normal : TextInput.Password
                inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                placeholderText: authDialog.agent.prompt || Theme.text("password")
                Accessible.name: placeholderText
                enabled: authDialog.agent.prompt.length > 0
                onAccepted: authOk.clicked()
            }
            TypeText {
                visible: authDialog.agent.error.length > 0
                text: Theme.text("authFailed")
                color: Theme.danger
                width: parent.width
                wrapMode: Text.Wrap
            }
            Row {
                width: parent.width
                spacing: 6
                ControlButton { text: Theme.text("cancel"); width: (parent.width - 6) / 2; onClicked: { secret.text = ""; authDialog.agent.cancel(); } }
                ControlButton {
                    id: authOk
                    objectName: "authOk"
                    text: Theme.text("authAllow")
                    selected: true
                    enabled: secret.text.length > 0 && authDialog.agent.prompt.length > 0
                    width: (parent.width - 6) / 2
                    onClicked: { authDialog.agent.respond(secret.text); secret.text = ""; }
                }
            }
        }
        background: PanelFrame { ink: Theme.accent; fill: Theme.bg }
    }

    PairingDialog {
        id: pairingDialog
        parent: viewport
    }

    FieldControls {
        id: fieldControls
        parent: viewport
        onSettingsRequested: window.go("settings")
    }

    GlitchPopup {
        id: help

        objectName: "helpPopup"
        parent: viewport
        anchors.centerIn: parent
        width: Math.min(460, viewport.width - 40)
        height: Math.min(560, viewport.height - 60)
        modal: true
        focus: true
        padding: 18
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

        contentItem: ColumnLayout {
            spacing: 12

            TypeText {
                text: Theme.text("help")
                font.family: Theme.display
                font.pixelSize: Theme.title
            }

            ScrollView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: availableWidth

                TypeText {
                    width: parent.width
                    text: Theme.text("helpBody")
                    wrapMode: Text.Wrap
                    font.pixelSize: 12 * Theme.scale
                    lineHeight: 1.2
                }

            }

            ControlButton {
                text: Theme.text("back")
                Layout.fillWidth: true
                onClicked: help.close()
            }

        }

        background: PanelFrame {
            fill: Theme.bg
            ink: Theme.accent
        }

    }

    // Power key held, or Field controls → Power. Restart and power off count down
    // and can be cancelled (as cacode: no confirmation dialog, an undo window instead).
    GlitchPopup {
        id: powerMenu
        event: true

        readonly property var power: Shell.powerManager
        objectName: "powerMenu"
        parent: viewport
        anchors.centerIn: parent
        width: Math.min(340, viewport.width - 40)
        height: powerActions.implicitHeight + padding * 2
        modal: true
        focus: true
        padding: 16
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        onClosed: power.cancel()

        Column {
            id: powerActions
            width: parent.width
            spacing: 10

            TypeText {
                text: powerMenu.power.pending.length
                      ? Theme.text(powerMenu.power.pending === "reboot" ? "restartingIn" : "poweringOffIn").replace("%1", powerMenu.power.remaining)
                      : Theme.text("powerMenu")
                width: parent.width
                font.family: Theme.display
                color: powerMenu.power.pending.length ? Theme.danger : Theme.ink
            }

            Repeater {
                model: powerMenu.power.pending.length ? [] : [
                    {id: "lock", title: "lockScreen"}, {id: "screen", title: "screenOff"},
                    {id: "screenshot", title: "cmdScreenshot", shot: true},
                    {id: "reboot", title: "powerRestart", device: true}, {id: "poweroff", title: "powerOff", device: true}]
                delegate: ControlButton {
                    required property var modelData
                    objectName: "power-" + modelData.id
                    visible: (!modelData.device || powerMenu.power.device) && (!modelData.shot || Shell.sessionMode)
                    text: Theme.text(modelData.title)
                    width: parent.width
                    destructive: modelData.device === true
                    onClicked: {
                        if (modelData.shot) { powerMenu.close(); Shell.screenshotFromMenu(); return; }
                        powerMenu.power.choose(modelData.id);
                        if (!modelData.device) powerMenu.close();
                    }
                }
            }

            ControlButton {
                objectName: "power-cancel"
                text: Theme.text("cancel")
                width: parent.width
                onClicked: powerMenu.close()
            }

        }

        background: PanelFrame {
            ink: Theme.accent
            fill: Theme.bg
        }

    }

    Connections {
        target: Shell.powerManager
        function onMenuRequested() { powerMenu.open(); }
    }
    // titan-gestured: while the menu is open every key goes to it — L lock, S screen,
    // R restart, P power off, ◁ / ⌫ cancel (Titan's power menu keys)
    Connections {
        target: powerMenu
        function onOpenedChanged() { Shell.titan.send({event: "power_menu", open: powerMenu.opened}); }
    }
    Connections {
        target: Shell.titan
        function onCommand(name, args) {
            if (name === "power_menu") { Shell.presentPage(Shell.page); powerMenu.open(); return; }
            if (name !== "power_menu_key" || !powerMenu.opened) return;
            const choice = {L: "lock", S: "screen", R: "reboot", P: "poweroff"}[args.key];
            if (choice && (powerMenu.power.device || choice === "lock" || choice === "screen")) {
                powerMenu.power.choose(choice);
                if (choice === "lock" || choice === "screen") powerMenu.close();
            } else if (["BACK", "BKSP", "HOME"].includes(args.key)) {
                if (powerMenu.power.pending.length) powerMenu.power.cancel();
                else powerMenu.close();
            }
        }
    }

    // An alarm or the timer rings: over any app (the shell comes forward), snooze or dismiss.
    // Space / the power and volume keys snooze, ↵ dismisses. Locked, the lock screen has the card.
    GlitchPopup {
        id: alarmScreen
        event: true
        objectName: "alarmScreen"
        readonly property var ringing: Shell.alarms.ringing
        parent: viewport
        anchors.centerIn: parent
        width: Math.min(520, viewport.width - 30)
        modal: true
        focus: true
        padding: 22
        closePolicy: Popup.NoAutoClose
        visible: !!ringing.id
        background: PanelFrame { ink: Theme.accent; fill: Theme.bg }
        ColumnLayout {
            width: parent.width
            spacing: 12
            focus: true
            Keys.onPressed: event => {
                if (event.key === Qt.Key_Space || event.key === Qt.Key_Escape) { Shell.alarms.snooze(); event.accepted = true; }
                else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) { Shell.alarms.dismiss(); event.accepted = true; }
            }
            SectionLabel { text: alarmScreen.ringing.timer ? Theme.text("timerTab") : Theme.text("alarm"); Layout.fillWidth: true }
            Decode {
                id: alarmTime
                source: alarmScreen.ringing.timer ? "00:00" : (alarmScreen.ringing.time || "")
                Layout.alignment: Qt.AlignHCenter
                font.family: Theme.display; font.weight: Font.Bold
                font.pixelSize: Theme.title * 4
                color: Theme.accent
                SequentialAnimation on opacity {   // the readout pulses while it rings
                    running: alarmScreen.visible && Shell.motion
                    loops: Animation.Infinite
                    NumberAnimation { to: 0.45; duration: 500; easing.type: Easing.InOutQuad }
                    NumberAnimation { to: 1; duration: 500; easing.type: Easing.InOutQuad }
                }
            }
            TypeText {
                text: alarmScreen.ringing.label || ""
                visible: text.length > 0
                Layout.alignment: Qt.AlignHCenter
                font.family: Theme.display; font.pixelSize: Theme.title
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                ControlButton {
                    objectName: "alarmSnooze"
                    text: Theme.text("snooze") + " +" + Shell.alarms.settings.snooze_min + " " + Theme.text("minutesShort")
                    Layout.fillWidth: true
                    Layout.preferredHeight: 64
                    onClicked: Shell.alarms.snooze()
                }
                ControlButton {
                    objectName: "alarmDismiss"
                    text: Theme.text("dismiss")
                    selected: true
                    Layout.fillWidth: true
                    Layout.preferredHeight: 64
                    onClicked: Shell.alarms.dismiss()
                }
            }
        }
        onOpened: alarmTime.play()
    }

    // A call in progress: answer/decline when ringing, then keypad, speaker, hang up.
    // ◁ hides it (the Phone page brings it back); it closes by itself when the call ends.
    // A call held to the ear (Shell.proximityNear): black over everything, every touch taken —
    // the cheek must not hang up or mute; the backlight is off meanwhile (Power)
    Popup {
        id: proximityCover
        objectName: "proximityCover"
        parent: Overlay.overlay
        x: 0; y: 0
        width: parent ? parent.width : 0
        height: parent ? parent.height : 0
        z: 10000
        modal: true
        dim: false
        padding: 0
        closePolicy: Popup.NoAutoClose
        visible: Shell.proximityNear
        focus: true
        background: Rectangle { color: "black" }
        contentItem: MouseArea {
            focus: true
            acceptedButtons: Qt.AllButtons
            hoverEnabled: true
            onWheel: wheel => wheel.accepted = true
            Keys.onPressed: event => event.accepted = true
        }
    }

    // Two SIMs, one radio (DSDS): the SIM of the call is named large; a call ringing on the other
    // SIM (or waiting on this one) is a second-line banner, never a second full screen; a call
    // the plugin refused meanwhile is a quiet notice (modemmanager-frontend.md §4.2, §4.3).
    GlitchPopup {
        id: callScreen
        event: true

        readonly property var call: Shell.modem.activeCall
        readonly property var second: Shell.modem.secondCall
        readonly property var notice: Shell.telephony.lineNotice
        readonly property string callState: call.stateName || ""
        readonly property bool ringing: callState === "ringing-in" || callState === "waiting"
        readonly property bool dual: Shell.modem.dual || Shell.modem.lines.length > 2
        readonly property var line: call.slot ? Shell.modem.line(call.slot) : null
        property bool keypad: false
        property int seconds: 0
        function who(number) {
            const name = number ? Shell.contacts.nameFor(number) : "";
            return name && name !== number ? name : number || Theme.text("unknownNumber");
        }
        objectName: "callScreen"
        parent: viewport
        anchors.centerIn: parent
        width: Math.min(420, viewport.width - 24)
        height: callColumn.implicitHeight + padding * 2
        modal: true
        focus: true
        padding: 18
        closePolicy: Popup.NoAutoClose
        onCallChanged: if (!call.path) close()
        onClosed: keypad = false

        Timer {
            interval: 1000
            repeat: true
            running: callScreen.opened && callScreen.callState === "active"
            triggeredOnStart: true
            onTriggered: callScreen.seconds = Shell.telephony.activeSince > 0 ? Math.floor((Date.now() - Shell.telephony.activeSince) / 1000) : 0
        }

        ColumnLayout {
            id: callColumn
            width: parent.width
            spacing: 10

            // "Incoming on SIM 2 · МегаФон": which number is being called matters with two
            RowLayout {
                visible: callScreen.dual && !!callScreen.call.slot
                objectName: "callSim"
                Layout.fillWidth: true
                spacing: 8
                SimBadge { line: callScreen.line; filled: true }
                TypeText {
                    text: (callScreen.ringing ? Theme.text("incomingOn") + " " : "") + (callScreen.call.lineTitle || "")
                    color: Theme.simColor(callScreen.call.lineColor)
                    font.family: Theme.display
                    font.pixelSize: callScreen.ringing ? Theme.title : Theme.normal
                    font.bold: callScreen.ringing
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                }
            }
            TypeText {
                text: callScreen.who(callScreen.call.Number || "")
                font.family: Theme.display
                font.pixelSize: Theme.title * 1.5
                Layout.fillWidth: true
                elide: Text.ElideRight
            }
            TypeText {
                text: (Theme.text("call_" + callScreen.callState) || callScreen.callState)
                      + (callScreen.callState === "active" ? " · " + Math.floor(callScreen.seconds / 60) + ":" + String(callScreen.seconds % 60).padStart(2, "0") : "")
                color: callScreen.ringing ? Theme.accent : Theme.muted
                font.family: Theme.mono
                Layout.fillWidth: true
            }
            // the second line: another SIM ringing during this call (before the plugin's busy
            // policy), or a call waiting on this SIM — decline it, or end this one and answer
            PanelFrame {
                objectName: "secondLine"
                visible: !!callScreen.second.path
                Layout.fillWidth: true
                implicitHeight: secondColumn.implicitHeight + 16
                fill: Theme.surface
                ink: Theme.simColor(callScreen.second.lineColor)
                ColumnLayout {
                    id: secondColumn
                    x: 10; y: 8
                    width: parent.width - 20
                    spacing: 6
                    RowLayout {
                        Layout.fillWidth: true
                        SimBadge { slot: callScreen.second.slot || 0; tint: callScreen.second.lineColor || ""; filled: true }
                        TypeText {
                            text: (callScreen.second.sameLine ? Theme.text("callWaiting") : Theme.text("secondLine") + " " + (callScreen.second.lineTitle || ""))
                                  + " · " + callScreen.who(callScreen.second.Number || "")
                            font.bold: true
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        ControlButton {
                            objectName: "secondDecline"
                            text: Theme.text("decline")
                            destructive: true
                            Layout.fillWidth: true
                            onClicked: Shell.modem.hangup(callScreen.second.path)
                        }
                        ControlButton {
                            objectName: "secondAnswer"
                            visible: !callScreen.second.sameLine
                            text: Theme.text("endAndAnswer").arg(callScreen.call.lineTag || "")
                            selected: true
                            Layout.fillWidth: true
                            onClicked: Shell.modem.endAndAccept(callScreen.second.path)
                        }
                    }
                }
            }
            // refused by the plugin while talking here: no ringing, a quiet line
            RowLayout {
                objectName: "lineNotice"
                visible: !!callScreen.notice.slot
                Layout.fillWidth: true
                SimBadge { slot: callScreen.notice.slot || 0; tint: Shell.modem.line(callScreen.notice.slot || 1) ? Shell.modem.line(callScreen.notice.slot || 1).color : "" }
                TypeText {
                    text: Theme.text("busyNotice").arg(callScreen.notice.title || "").arg(callScreen.notice.name || callScreen.notice.number || Theme.text("unknownNumber")).arg(callScreen.notice.onTitle || "")
                    color: Theme.muted
                    font.pixelSize: Theme.small
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                ControlButton { text: "✕"; Accessible.name: Theme.text("close"); onClicked: Shell.telephony.dismissNotice() }
            }
            TypeText {
                visible: text.length > 0
                text: callScreen.line ? Theme.message(callScreen.line.lastError) : ""
                color: Theme.danger
                font.pixelSize: Theme.small
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            GridLayout {
                visible: callScreen.keypad
                columns: 3
                rowSpacing: 6
                columnSpacing: 6
                Layout.fillWidth: true
                Repeater {
                    model: ["1", "2", "3", "4", "5", "6", "7", "8", "9", "*", "0", "#"]
                    delegate: ControlButton {
                        required property string modelData
                        text: modelData
                        Layout.fillWidth: true
                        onClicked: Shell.modem.dtmf(callScreen.call.path, modelData)
                    }
                }
            }
            RowLayout {
                visible: callScreen.ringing
                Layout.fillWidth: true
                ControlButton { objectName: "callAnswer"; text: Theme.text("answer"); selected: true; Layout.fillWidth: true; onClicked: Shell.modem.accept(callScreen.call.path) }
                ControlButton { objectName: "callDecline"; text: Theme.text("decline"); destructive: true; Layout.fillWidth: true; onClicked: Shell.modem.hangup(callScreen.call.path) }
            }
            RowLayout {
                visible: !callScreen.ringing
                Layout.fillWidth: true
                ControlButton {
                    visible: Shell.telephony.speakerAvailable
                    text: Theme.text("speaker")
                    selected: Shell.telephony.speaker
                    Layout.fillWidth: true
                    onClicked: Shell.telephony.setSpeaker(!Shell.telephony.speaker)
                }
                ControlButton { text: Theme.text("keypad"); selected: callScreen.keypad; Layout.fillWidth: true; onClicked: callScreen.keypad = !callScreen.keypad }
            }
            ControlButton {
                visible: !callScreen.ringing
                objectName: "callHangup"
                text: Theme.text("hangUp")
                destructive: true
                Layout.fillWidth: true
                onClicked: Shell.modem.hangup(callScreen.call.path)
            }
            ControlButton { text: Theme.text("hideCall") + " ⌄"; Layout.fillWidth: true; onClicked: callScreen.close() }
        }

        background: PanelFrame {
            ink: callScreen.ringing ? Theme.simColor(callScreen.dual ? callScreen.call.lineColor : "") : Theme.line
            fill: Theme.bg
            // a starred contact rings with a heartbeat of the frame
            PanelFrame {
                id: favoriteRing
                anchors.fill: parent
                anchors.margins: -4
                role: "focus"
                ink: Theme.accent
                visible: callScreen.ringing && Shell.infoEffects && Shell.contacts.favoriteFor(callScreen.call.Number || "")
                SequentialAnimation on opacity {
                    running: favoriteRing.visible && Shell.motion
                    loops: Animation.Infinite
                    NumberAnimation { to: 1; duration: 110 }
                    NumberAnimation { to: 0.25; duration: 140 }
                    NumberAnimation { to: 1; duration: 110 }
                    NumberAnimation { to: 0.1; duration: 640 }
                }
            }
        }
    }

    Connections {
        target: Shell.telephony
        function onShowCall() { callScreen.open(); }
        function onChooseSim(kind, number, text) { simPicker.ask(kind, number, text); }
    }
    SimPicker { id: simPicker; parent: viewport }

    GlitchPopup {
        id: taskMenu

        property string taskId: ""

        objectName: "taskMenu"
        parent: viewport
        anchors.centerIn: parent
        width: 300
        height: taskActions.implicitHeight + padding * 2
        modal: true
        focus: true
        padding: 16
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

        Column {
            id: taskActions
            width: parent.width
            spacing: 10

            TypeText {
                text: {
                    Shell.windowTasks;
                    Shell.language;
                    return Shell.taskName(taskMenu.taskId);
                }
                width: parent.width
                font.family: Theme.display
            }

            // a second screen is connected: the window can go there (a monitor, a dock)
            ControlButton {
                objectName: "taskOtherScreen"
                visible: taskMenu.taskId.startsWith("window:") && ((Shell.devices.data.display || {}).outputs || []).length > 1
                text: Theme.text("moveToOtherScreen")
                width: parent.width
                onClicked: { Shell.moveToOtherScreen(taskMenu.taskId); taskMenu.close(); }
            }

            ControlButton {
                text: Theme.text("closeTask")
                width: parent.width
                destructive: true
                onClicked: {
                    Shell.closeTask(taskMenu.taskId);
                    taskMenu.close();
                }
            }

            ControlButton {
                text: Theme.text("cancel")
                width: parent.width
                onClicked: taskMenu.close()
            }

        }

        background: PanelFrame {
            ink: Theme.accent
            fill: Theme.bg
        }

    }

    Connections {
        target: Shell
        function onFieldControlsRequested() { fieldControls.open(); }
        function onBackRequested() { window.back(); }
        function onSettingsSearchRequested(text) { if (pageLoader.item && pageLoader.item.search) pageLoader.item.search(text); }
        function onSearchRequested() { if (pageLoader.item && pageLoader.item.focusSearch) pageLoader.item.focusSearch(); }
        function onSettingsSectionRequested(section) {
            if (pageLoader.item && Shell.page === "settings") pageLoader.item.navigate(section);
        }
        function onPanelSettingsRequested() {
            if (pageLoader.item && Shell.page === "settings") pageLoader.item.navigate("panel");
        }
        function onNotificationSettingsRequested() {
            if (pageLoader.item && Shell.page === "settings") pageLoader.item.navigate("notifications");
        }
    }

    Connections {
        function onTaskContext(id) {
            taskMenu.taskId = id;
            if (id.startsWith("window:")) Shell.devices.refresh("display");
            taskMenu.open();
        }

        function onHelpRequested() {
            help.open();
        }

        target: pageLoader.item
        ignoreUnknownSignals: true
    }

}
