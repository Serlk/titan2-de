import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtCore as QtCore

FocusScope {
    id: root
    objectName: "settingsRoot"
    property string section: ""
    // one section only, without the list or its back (the welcome guide embeds network and SIM)
    property string fixedSection: ""
    Component.onCompleted: if (fixedSection.length) navigate(fixedSection)
    readonly property bool modalOpen: editor.opened || confirmation.opened || (content.item && content.item.modalOpen === true)
    readonly property var service: Shell.devices
    readonly property var categories: [
        {id: "network", icon: "wifi", title: "networkSettings", hint: "networkHint"},
        {id: "hotspot", icon: "hotspot", title: "hotspotSettings", hint: "hotspotSettingsHint"},
        {id: "mobile", icon: "sim", title: "mobileSettings", hint: "mobileHint"},
        {id: "vpn", icon: "shield", title: "vpnSettings", hint: "vpnHint"},
        {id: "bluetooth", icon: "bluetooth", title: "bluetoothSettings", hint: "bluetoothHint"},
        {id: "location", icon: "location", title: "locationSettings", hint: "locationSettingsHint"},
        {id: "notifications", icon: "notes", title: "notificationsSettings", hint: "notificationsHint"},
        {id: "audio", icon: "audio", title: "audioSettings", hint: "audioHint"},
        {id: "display", icon: "display", title: "displaySettings", hint: "displayHint"},
        {id: "appearance", icon: "settings", title: "appearance", hint: "themeHint"},
        {id: "accessibility", icon: "access", title: "accessibilitySettings", hint: "accessibilityHint"},
        {id: "panel", icon: "display", title: "panelSettings", hint: "panelHint"},
        {id: "gestures", icon: "expand", title: "gestureSettings", hint: "gestureSettingsHint"},
        {id: "power", icon: "power", title: "powerSettings", hint: "powerHint"},
        {id: "security", icon: "fingerprint", title: "securitySettings", hint: "securityHint"},
        {id: "locale", icon: "keyboard", title: "localeSettings", hint: "localeHint"},
        {id: "keyboard", icon: "keyboard", title: "keyboardSettings", hint: "keyboardHint"},
        {id: "defaults", icon: "app", title: "defaultApps", hint: "defaultsHint"},
        {id: "storage", icon: "files", title: "storageSettings", hint: "storageHint"},
        {id: "updates", icon: "updates", title: "updatesSettings", hint: "updatesHint"},
        {id: "backup", icon: "backup", title: "backupSettings", hint: "backupSettingsHint"},
        {id: "session", icon: "system", title: "sessionSettings", hint: "sessionHint"}
    ]
    // single settings for the search: section, its words in both languages, the label shown
    // ("ru|en"); typing on the root searches, ↵ opens the first match
    readonly property var settingsIndex: [
        {id: "network", label: "Wi-Fi|Wi-Fi", words: "wifi wi-fi вайфай сеть network беспровод"},
        {id: "hotspot", label: "Точка доступа|Hotspot", words: "точка доступа hotspot раздать модем tethering раздача"},
        {id: "hotspot", label: "Точка доступа через VPN|Hotspot through VPN", words: "точка доступа vpn впн раздать через hotspot tethering"},
        {id: "network", label: "Режим полёта|Airplane mode", words: "полёт полет самолёт airplane flight"},
        {id: "mobile", label: "Мобильные данные|Mobile data", words: "мобильные данные интернет mobile data apn роуминг roaming"},
        {id: "mobile", label: "SIM-карты|SIM cards", words: "sim сим симка две основная primary pin puk оператор operator"},
        {id: "vpn", label: "VPN|VPN", words: "vpn впн wireguard openvpn туннель tunnel"},
        {id: "bluetooth", label: "Bluetooth|Bluetooth", words: "bluetooth блютуз наушники headphones сопряжение pair"},
        {id: "location", label: "Местоположение|Location", words: "местоположение геолокация gps gnss глонасс спутники приёмник location satellites receiver"},
        {id: "location", label: "A-GPS|A-GPS", words: "agps a-gps epo qepo ускорение первый фикс assistance fix"},
        {id: "notifications", label: "Не беспокоить|Do not disturb", words: "не беспокоить dnd тишина quiet do not disturb"},
        {id: "notifications", label: "Режим звонка|Ringer mode", words: "звонок мелодия вибрация без звука ringer ringtone vibrate silent"},
        {id: "notifications", label: "Баннеры и звук уведомлений|Banners and sounds", words: "баннер уведомления звук banner notification sound"},
        {id: "notifications", label: "Блокировка программ|Blocked apps", words: "заблокировать программы block apps"},
        {id: "audio", label: "Громкость|Volume", words: "громкость звук динамик выход микрофон volume speaker output microphone"},
        {id: "display", label: "Яркость|Brightness", words: "яркость подсветка brightness backlight"},
        {id: "display", label: "Автояркость|Automatic brightness", words: "автояркость датчик света auto brightness light sensor adaptive"},
        {id: "display", label: "Масштаб и разрешение|Scale and resolution", words: "масштаб разрешение экран scale resolution output dpi"},
        {id: "locale", label: "Погода: город|Weather city", words: "погода город weather city"},
        {id: "appearance/tune", label: "Режим: Calm, Overdrive, Night Ops|Mode: Calm, Overdrive, Night ops", words: "режим calm standard overdrive night ops ночь спокойный глитч glitch intensity"},
        {id: "appearance/tune", label: "Палитра|Palette", words: "палитра цвет тема красный янтарный palette color theme red amber phosphor"},
        {id: "appearance/tune", label: "Стиль|Style", words: "стиль hardline raster relay style"},
        {id: "appearance/tune", label: "Мерцание текстуры|Texture flicker", words: "мерцание зерно шум текстура батарея flicker grain noise texture battery"},
        {id: "appearance/tune", label: "Анимации и текстура|Motion and texture", words: "анимации движение текстура эффекты motion animation texture effects"},
        {id: "appearance/tune", label: "Размер текста|Text size", words: "шрифт текст размер крупнее font text size larger"},
        {id: "panel", label: "Верхняя панель|Top panel", words: "панель часы дата сигнал panel clock date signal"},
        {id: "gestures", label: "Свайпы с краёв|Edge swipes", words: "жесты свайп края назад домой недавние gestures swipe edges back home recent"},
        {id: "gestures", label: "Ползунки в шторке|Shade sliders", words: "шторка ползунки яркость громкость shade sliders brightness volume"},
        {id: "power", label: "Экран гаснет через|Screen off after", words: "экран гаснет тайм-аут сон screen timeout off sleep"},
        {id: "security", label: "Блокировка: PIN, пароль|Lock: PIN, password", words: "блокировка pin пин пароль защита lock password protection"},
        {id: "security", label: "Отпечатки пальцев|Fingerprints", words: "отпечаток отпечатки палец сканер fingerprint finger sensor"},
        {id: "security", label: "Экран блокировки: уведомления, музыка|Lock screen: notifications, music", words: "экран блокировки уведомления музыка приватность lock screen privacy media"},
        {id: "locale", label: "Язык|Language", words: "язык русский английский language russian english"},
        {id: "locale", label: "Часовой пояс|Time zone", words: "часовой пояс время timezone time"},
        {id: "keyboard", label: "Клавиатура: подсказки, исправления|Keyboard: suggestions, corrections", words: "клавиатура подсказки автокоррекция исправления буфер раскладка keyboard suggestions autocorrect clipboard layout"},
        {id: "defaults", label: "Программы по умолчанию|Default apps", words: "по умолчанию браузер программы default browser apps"},
        {id: "storage", label: "Память|Storage", words: "память диск место storage disk space"},
        {id: "session", label: "Выход и сеанс|Session", words: "выход сеанс перезапуск logout session suspend"},
        {id: "appearance/looks", label: "Темы|Themes", words: "тема темы вид look theme повседневный солнце ночь терминал"},
        {id: "appearance/personal", label: "Названия и заголовки|Names and captions", words: "названия переименовать подписи заголовки names rename labels captions слова words словарь"},
        {id: "appearance/personal", label: "Обои|Wallpaper", words: "обои фон фото картинка wallpaper background photo picture"},
        {id: "appearance/auto", label: "Тема по свету и закату|Theme by light and sunset", words: "авто автоматически солнце закат ночь датчик auto sunset night sun sensor"},
        {id: "accessibility", label: "Крупный текст|Large text", words: "крупный текст шрифт размер 200 large text font size доступность accessibility"},
        {id: "accessibility", label: "Экранный диктор|Screen reader", words: "диктор чтение экрана orca screen reader незрячие blind"},
        {id: "updates", label: "Обновления|Updates", words: "обновления обновить пакеты update upgrade packages flatpak"},
        {id: "backup", label: "Резервная копия|Backup", words: "резервная копия бэкап восстановить перенос backup restore migrate"},
        {id: "notifications", label: "Тихие часы|Quiet hours", words: "тихие часы расписание ночь не беспокоить quiet hours schedule"},
        {id: "power", label: "Порог зарядки|Charge limit", words: "порог зарядки батарея 80 charge limit battery"}
    ]
    readonly property var matches: {
        const q = filter.text.trim().toLowerCase();
        const shown = root.categories.filter(c => c.id !== "keyboard" || Shell.keyboard.available);
        const rows = shown.map(c => ({id: c.id, icon: c.icon, title: Theme.text(c.title), hint: Theme.text(c.hint)}));
        if (!q.length) return rows;
        const ru = Shell.language === "ru";
        const out = rows.filter(r => (r.title + " " + r.hint).toLowerCase().includes(q));
        for (const e of root.settingsIndex) {
            const section = shown.find(c => c.id === e.id.split("/")[0]);
            if (!section) continue;
            const label = e.label.split("|")[ru ? 0 : 1];
            if (!(label + " " + e.words).toLowerCase().includes(q)) continue;
            if (out.some(r => r.title === label)) continue;
            out.push({id: e.id, icon: section.icon, title: label, hint: Theme.text(section.title)});
        }
        return out;
    }
    // typing on the sections list searches
    Keys.onPressed: event => {
        if (root.section.length || filter.activeFocus || !event.text.length || !event.text.trim().length
            || (event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier))) return;
        filter.text += event.text;
        filter.forceActiveFocus();
        event.accepted = true;
    }
    signal helpRequested()
    // "настройки яркость" on home: the sections, searched
    function search(text) { section = ""; filter.text = text; filter.forceActiveFocus(); }
    function back() {
        if (content.item && content.item.modalOpen === true && content.item.closeDialogs()) return true;
        if (content.item && typeof content.item.back === "function" && content.item.back()) return true;
        if (editor.opened) { editor.close(); return true; }
        if (confirmation.opened) { confirmation.close(); return true; }
        if (section.length && !fixedSection.length) { section = ""; return true; }
        return false;
    }
    // "appearance/personal": a section and its tab (deep links from the search and the shade)
    function navigate(target) {
        const id = String(target).split("/")[0], tab = String(target).split("/")[1] || "";
        section = id;
        if (tab.length) Qt.callLater(() => { if (content.item && content.item.tab !== undefined) content.item.tab = tab; });
        service.clearMessage();
        if (id === "notifications") Shell.notifications.markRead();
        if (!["appearance", "notifications", "keyboard", "panel", "accessibility", "updates", "backup", "gestures", "security", "hotspot", "location"].includes(id)) service.refresh(id === "vpn" ? "network" : id);
        if (id === "mobile") service.refresh("network");
    }
    function ask(action, args, title, hint, fields, danger) {
        editor.action = action; editor.arguments = args;
        editor.edit(Theme.text(title), Theme.text(hint), fields || [], danger);
    }
    function confirm(action, args, title, hint) {
        confirmation.action = action; confirmation.arguments = args;
        confirmation.submitLabel = Theme.text(title);
        confirmation.edit(Theme.text(title), Theme.text(hint), [], true);
    }
    ColumnLayout {
        anchors.fill: parent
        spacing: 8
        RowLayout {
            visible: root.section.length > 0 && !root.fixedSection.length
            Layout.fillWidth: true
            IconButton {
                glyph: "back"
                text: Theme.text("back")
                // the page's own way back first (a fingerprint enrollment is cancelled, a dialog
                // closed), as the back key does
                onClicked: root.back()
            }
            TypeText {
                text: {
                    const item = root.categories.find(c => c.id === root.section);
                    return item ? Theme.text(item.title) : "";
                }
                font.family: Theme.display
                font.bold: true
                Layout.fillWidth: true
            }
            ControlButton {
                text: Theme.text("refresh")
                visible: !["appearance", "notifications", "keyboard", "panel", "accessibility", "updates", "backup", "gestures", "security", "hotspot", "location"].includes(root.section)
                onClicked: {
                    service.refresh(root.section === "vpn" ? "network" : root.section);
                    if (root.section === "mobile") service.refresh("network");
                }
            }
        }
        SettingInput {
            id: filter
            objectName: "settingsSearch"
            Layout.fillWidth: true
            visible: root.section.length === 0
            placeholderText: Theme.text("searchSettings")
            Accessible.name: placeholderText
            onAccepted: if (root.matches.length) { root.navigate(root.matches[0].id); text = ""; }
        }
        ListView {
            visible: root.section.length === 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 4
            boundsBehavior: Flickable.StopAtBounds
            model: root.matches
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            delegate: ControlButton {
                required property var modelData
                objectName: "category-" + modelData.id
                width: ListView.view.width
                height: Math.max(62, categoryText.implicitHeight + 16)
                onClicked: root.navigate(modelData.id)
                contentItem: RowLayout {
                    spacing: 12
                    Glyph { name: modelData.icon; color: Theme.accent }
                    ColumnLayout {
                        id: categoryText
                        Layout.fillWidth: true
                        spacing: 3
                        TypeText { text: modelData.title; font.family: Theme.display; font.bold: true; Layout.fillWidth: true }
                        TypeText { text: modelData.hint; color: Theme.muted; font.pixelSize: Theme.small; Layout.fillWidth: true }
                    }
                    TypeText { text: "›"; color: Theme.accent }
                }
            }
        }
        Loader {
            id: content
            visible: root.section.length > 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            source: !root.section.length ? "" : root.section === "appearance" ? "AppearanceSettings.qml"
                  : root.section === "accessibility" ? "AccessibilitySettings.qml"
                  : root.section === "updates" ? "UpdatesSettings.qml"
                  : root.section === "backup" ? "BackupSettings.qml"
                  : root.section === "gestures" ? "GestureSettings.qml"
                  : root.section === "security" ? "SecuritySettings.qml"
                  : root.section === "keyboard" ? "KeyboardSettings.qml"
                  : root.section === "hotspot" ? "HotspotSettings.qml"
                  : root.section === "location" ? "LocationSettings.qml"
                  : root.section === "network" || root.section === "vpn" ? "NetworkSettings.qml"
                  : root.section === "panel" ? "PanelSettings.qml" : "DeviceSettings.qml"
            onLoaded: {
                if (!["appearance", "keyboard", "panel", "accessibility", "updates", "backup", "gestures", "security", "hotspot", "location"].includes(root.section)) {
                    item.controller = root;
                    item.section = Qt.binding(() => root.section);
                }
            }
        }
        // the last word of an action fades: a success in 8 s, a failure in 20
        Timer {
            id: messageFade
            interval: ["settingsApplied", "openedSession", "settingsProfileCreated"].includes(service.message) ? 8000 : 20000
            property string shown: ""
            onTriggered: service.clearMessage()
        }
        Connections {
            target: service
            function onChanged() {
                if (service.message === messageFade.shown) return;
                messageFade.shown = service.message;
                if (service.message.length) messageFade.restart(); else messageFade.stop();
            }
        }
        TypeText {
            objectName: "settingsMessage"
            visible: service.busy || service.message.length > 0
            text: Theme.text(service.busy && !service.message.length ? "settingsWorking" : service.message)
            font.pixelSize: Theme.small
            wrapMode: Text.Wrap
            Layout.fillWidth: true
            color: Theme.accent
        }
    }
    Connections {
        target: content.item
        ignoreUnknownSignals: true
        function onHelpRequested() { root.helpRequested(); }
    }
    SettingsForm {
        id: editor
        parent: root
        objectName: "settingsEditor"
        property string action
        property var arguments: ({})
        onSubmitted: values => {
            if (action === "wifiHotspot" && values.ssid) hotspotName.name = values.ssid;   // the shade's hotspot tile
            root.submit(editor, action, Object.assign({}, arguments, values));
        }
    }
    QtCore.Settings { id: hotspotName; category: "hotspot"; property string name: "Field Signal" }
    SettingsForm {
        id: confirmation
        parent: root
        objectName: "settingsConfirmation"
        property string action
        property var arguments: ({})
        onSubmitted: values => {
            Shell.flushNote();
            root.submit(confirmation, action, arguments);
        }
    }
    // A form closes once its action is taken (started, done, or that target busy already); with
    // a wrong value it stays, saying so. The answer is Devices.performed — in the settings
    // program the call reaches the shell after the press, so nothing is read at once.
    function actionKey(action, args) { return args.id || args.device || action; }
    function submit(form, action, args) {
        // the power menu's restart and power-off (the phone: no logind), with its countdown
        if (action.startsWith("power:")) { Shell.powerManager.choose(action.slice(6)); form.close(); return; }
        form.waiting = actionKey(action, args);
        service.perform(action, args);
    }
    Connections {
        target: service
        function onPerformed(key, result) {
            for (const form of [editor, confirmation]) {
                if (form.waiting !== key) continue;
                form.waiting = "";
                if (result !== "invalid") form.close();
            }
        }
        function onProfileLoaded(p) {
            if (!p.available) return;
            root.ask("profileIp", {id: p.uuid}, "ipSettings", "ipHint", [
                {key: "method", label: Theme.text("ipMethod"), kind: "choice", value: p["ipv4.method"], choices: [{label: "DHCP", value: "auto"}, {label: Theme.text("manual"), value: "manual"}]},
                {key: "address", label: Theme.text("ipAddress"), value: p["ipv4.addresses"], placeholder: "192.168.1.20/24"},
                {key: "gateway", label: Theme.text("gateway"), value: p["ipv4.gateway"]},
                {key: "dns", label: "DNS", value: p["ipv4.dns"], placeholder: "1.1.1.1, 9.9.9.9"},
                {key: "ipv6", label: "IPv6", kind: "toggle", value: p["ipv6.method"] !== "disabled"}
            ]);
        }
    }
}
