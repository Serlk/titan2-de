import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Appearance: looks first. A look is a whole theme picked by name; "Make it yours" changes the
// current look (its names, captions, words, wallpaper, accent); "Fine tune" moves each axis by
// hand (form, light, character, text); "Automatic" lets light and the hour pick the look.
FocusScope {
    id: root
    objectName: "appearanceRoot"
    property string tab: "looks"          // looks | personal | tune | auto
    property string page: ""              // a sub-page: labels | wallpaper | import
    property string menuLook: ""
    readonly property bool modalOpen: lookMenu.opened || nameDialog.opened
    signal helpRequested()
    function closeDialogs() {
        if (lookMenu.opened) { lookMenu.close(); return true; }
        if (nameDialog.opened) { nameDialog.close(); return true; }
        return false;
    }
    // ◁ / Esc: a sub-page first, then the section
    function back() {
        if (page.length) { page = ""; return true; }
        return false;
    }
    function lookTitle(id) {
        const l = Shell.looks.all.find(x => x.id === id);
        return l ? l.name : id;
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        // the tabs (hidden on a sub-page, which has its own back)
        Row {
            id: tabs
            visible: !root.page.length
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.touchTarget
            spacing: 4
            Repeater {
                model: ["looks", "personal", "tune", "auto"]
                delegate: ControlButton {
                    required property string modelData
                    objectName: "appearanceTab-" + modelData
                    width: (tabs.width - 12) / 4
                    text: Theme.text("appearanceTab_" + modelData)
                    selected: root.tab === modelData
                    onClicked: root.tab = modelData
                }
            }
        }
        RowLayout {
            visible: root.page.length > 0
            Layout.fillWidth: true
            IconButton { glyph: "back"; text: Theme.text("back"); onClicked: root.page = "" }
            TypeText {
                text: Theme.text(root.page === "labels" ? "lookLabels" : root.page === "wallpaper" ? "wallpaper" : "lookImport")
                font.family: Theme.display; font.bold: true
                Layout.fillWidth: true
            }
        }

        Loader {
            Layout.fillWidth: true
            Layout.fillHeight: true
            sourceComponent: root.page === "labels" ? labelsPage : root.page === "wallpaper" ? wallpaperPage
                           : root.page === "import" ? importPage
                           : root.tab === "personal" ? personalTab : root.tab === "tune" ? tuneTab
                           : root.tab === "auto" ? autoTab : looksTab
        }
    }

    // ---------------------------------------------------------------- looks
    Component {
        id: looksTab
        ScrollView {
            contentWidth: availableWidth
            clip: true
            ColumnLayout {
                width: parent.width - 4
                spacing: 8
                TypeText {
                    text: Theme.text("looksHint")
                    color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                GridLayout {
                    Layout.fillWidth: true
                    columns: root.width > 520 ? 3 : 2
                    columnSpacing: 6
                    rowSpacing: 6
                    Repeater {
                        model: Shell.looks.all
                        delegate: LookCard {
                            required property var modelData
                            objectName: "look-" + modelData.id
                            look: modelData
                            Layout.fillWidth: true
                            Layout.preferredWidth: 10
                            onPicked: Theme.call("", "applyLook", [modelData.id])
                            onMenuRequested: { root.menuLook = modelData.id; lookMenu.open(); }
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    ControlButton {
                        objectName: "lookSaveAs"
                        text: Theme.text("lookSaveAs")
                        Layout.fillWidth: true
                        onClicked: { nameField.text = Shell.lookName; nameDialog.open(); }
                    }
                    ControlButton {
                        objectName: "lookImport"
                        text: Theme.text("lookImport")
                        Layout.fillWidth: true
                        onClicked: root.page = "import"
                    }
                }
                TypeText {
                    text: Theme.text("lookHoldHint")
                    color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                    Layout.bottomMargin: 4
                }
            }
        }
    }

    // ---------------------------------------------------------------- make it yours
    Component {
        id: personalTab
        ScrollView {
            contentWidth: availableWidth
            clip: true
            ColumnLayout {
                width: parent.width - 4
                spacing: 9
                TypeText {
                    text: Theme.text("personalHint").arg(Shell.lookName)
                    color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                // names
                SectionLabel { Layout.fillWidth: true; text: Theme.text("lookLabels"); detail: String(Object.keys(Shell.labels).length).padStart(2, "0") }
                ControlButton {
                    objectName: "openLabels"
                    text: Theme.text("lookLabelsEdit")
                    Layout.fillWidth: true
                    onClicked: root.page = "labels"
                }
                // words
                SectionLabel { Layout.fillWidth: true; text: Theme.text("vocabulary"); Layout.topMargin: 4 }
                RowLayout {
                    Layout.fillWidth: true
                    Repeater {
                        model: ["plain", "field"]
                        delegate: ControlButton {
                            required property string modelData
                            objectName: "vocabulary-" + modelData
                            text: Theme.text("vocabulary_" + modelData)
                            selected: Shell.vocabulary === modelData
                            Layout.fillWidth: true
                            onClicked: Shell.vocabulary = modelData
                        }
                    }
                }
                TypeText {
                    text: Theme.text("vocabularyHint_" + Shell.vocabulary)
                    color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                // captions
                SectionLabel { Layout.fillWidth: true; text: Theme.text("captions"); Layout.topMargin: 4 }
                SectionLabel { Layout.fillWidth: true; text: Theme.text("captionSample"); detail: "01" }
                GridLayout {
                    Layout.fillWidth: true
                    columns: 4
                    columnSpacing: 6
                    rowSpacing: 6
                    Repeater {
                        model: ["asis", "upper", "title", "lower"]
                        delegate: ControlButton {
                            required property string modelData
                            objectName: "caption-case-" + modelData
                            text: Theme.text("case_" + modelData)
                            selected: (Shell.heading["case"] || "upper") === modelData
                            Layout.fillWidth: true
                            onClicked: Shell.setHeading("case", modelData)
                        }
                    }
                    Repeater {
                        model: [{id: "auto", sample: "A"}, {id: "none", sample: "Aa"}, {id: "slashes", sample: "// Aa"}, {id: "brackets", sample: "[ Aa ]"},
                                {id: "chevron", sample: "> Aa"}, {id: "underscore", sample: "Aa_"}, {id: "hash", sample: "# Aa"}, {id: "dots", sample: "· Aa ·"}]
                        delegate: ControlButton {
                            required property var modelData
                            objectName: "caption-decor-" + modelData.id
                            text: modelData.id === "auto" ? Theme.text("decorAuto") : modelData.sample
                            selected: (Shell.heading.decor || "auto") === modelData.id
                            Layout.fillWidth: true
                            onClicked: Shell.setHeading("decor", modelData.id)
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    TypeText { text: Theme.text("letterSpacing"); color: Theme.muted; font.pixelSize: Theme.small }
                    SettingSlider {
                        objectName: "captionSpacing"
                        from: 0; to: 4; stepSize: 0.2
                        value: Theme.headingSpacing
                        Layout.fillWidth: true
                        Accessible.name: Theme.text("letterSpacing")
                        onMoved: Shell.setHeading("spacing", value)
                    }
                }
                // wallpaper
                SectionLabel { Layout.fillWidth: true; text: Theme.text("wallpaper"); Layout.topMargin: 4 }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Rectangle {
                        Layout.preferredWidth: 96
                        Layout.preferredHeight: 96
                        color: Theme.bg
                        border.color: Theme.line
                        Image {
                            anchors.fill: parent
                            anchors.margins: 1
                            source: Shell.wallpaper.source || ""
                            sourceSize: Qt.size(192, 192)
                            fillMode: Image.PreserveAspectCrop
                            asynchronous: true
                        }
                        TypeText { anchors.centerIn: parent; visible: !Shell.wallpaper.source; text: "—"; color: Theme.muted }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        ControlButton {
                            objectName: "wallpaperChoose"
                            text: Theme.text(Shell.wallpaper.source ? "wallpaperChange" : "wallpaperChoose")
                            Layout.fillWidth: true
                            onClicked: root.page = "wallpaper"
                        }
                        ControlButton {
                            objectName: "wallpaperRemove"
                            visible: !!Shell.wallpaper.source
                            text: Theme.text("wallpaperRemove")
                            destructive: true
                            Layout.fillWidth: true
                            onClicked: Shell.setWallpaper("")
                        }
                    }
                }
                GridLayout {
                    visible: !!Shell.wallpaper.source
                    Layout.fillWidth: true
                    columns: 4
                    columnSpacing: 6
                    Repeater {
                        model: ["duotone", "dither", "halftone", "photo"]
                        delegate: ControlButton {
                            required property string modelData
                            objectName: "treatment-" + modelData
                            text: Theme.text("treatment_" + modelData)
                            selected: Shell.wallpaper.treatment === modelData
                            Layout.fillWidth: true
                            onClicked: Shell.setWallpaperOption("treatment", modelData)
                        }
                    }
                }
                RowLayout {
                    visible: !!Shell.wallpaper.source
                    Layout.fillWidth: true
                    TypeText { text: Theme.text("wallpaperStrength"); color: Theme.muted; font.pixelSize: Theme.small }
                    SettingSlider {
                        from: 0.1; to: 1; stepSize: 0.05
                        value: Shell.wallpaper.strength || 0.55
                        Layout.fillWidth: true
                        Accessible.name: Theme.text("wallpaperStrength")
                        onPressedChanged: if (!pressed) Shell.setWallpaperOption("strength", value)
                    }
                }
                GridLayout {
                    visible: !!Shell.wallpaper.source
                    Layout.fillWidth: true
                    columns: 3
                    columnSpacing: 6
                    Repeater {
                        model: [{key: "home", label: "wallpaperHome"}, {key: "lock", label: "wallpaperLock"}, {key: "accentFromPhoto", label: "wallpaperAccent"}]
                        delegate: ControlButton {
                            required property var modelData
                            objectName: "wallpaper-" + modelData.key
                            text: Theme.text(modelData.label) + " · " + Theme.text(Shell.wallpaper[modelData.key] ? "on" : "off")
                            selected: Shell.wallpaper[modelData.key] === true
                            Layout.fillWidth: true
                            onClicked: Shell.setWallpaperOption(modelData.key, !Shell.wallpaper[modelData.key])
                        }
                    }
                }
                // accent
                SectionLabel { Layout.fillWidth: true; text: Theme.text("accentColor"); Layout.topMargin: 4 }
                Flow {
                    Layout.fillWidth: true
                    spacing: 6
                    Repeater {
                        model: ["", "#7cb7ff", "#5fd3c4", "#8fdc6a", "#efb84d", "#ff8a5c", "#ed5576", "#c48be3", "#1f4f96", "#b4441b"]
                        delegate: Item {
                            required property string modelData
                            readonly property bool chosen: (Shell.theme.accent || "") === modelData || (!modelData.length && !Shell.wallpaper.accentFromPhoto && ((Shell.looks.all.find(l => l.id === Shell.look) || {}).colors || {}).accent === undefined)
                            objectName: "accent-" + (modelData.length ? modelData.slice(1) : "default")
                            width: Theme.touchTarget; height: Theme.touchTarget
                            Accessible.role: Accessible.Button
                            Accessible.name: modelData.length ? modelData : Theme.text("accentDefault")
                            Accessible.onPressAction: Shell.setLookColor("accent", modelData)
                            PanelFrame { anchors.fill: parent; role: parent.chosen ? "focus" : "panel"; ink: parent.chosen ? Theme.ink : Theme.line }
                            Rectangle {
                                anchors.centerIn: parent
                                width: parent.width - 14; height: width
                                radius: Shell.style === "studio" ? width / 2 : 0
                                color: modelData.length ? modelData : "transparent"
                                border.color: Theme.muted
                                TypeText { anchors.centerIn: parent; visible: !modelData.length; text: "A"; color: Theme.muted }
                            }
                            TapHandler { onTapped: Shell.setLookColor("accent", modelData) }
                        }
                    }
                }
                // the boot splash in this look's colors (files for Plymouth and pbsplash)
                SectionLabel { Layout.fillWidth: true; text: Theme.text("bootSplash"); Layout.topMargin: 4 }
                ControlButton {
                    objectName: "bootSplash"
                    text: Theme.text("bootSplashMake")
                    Layout.fillWidth: true
                    onClicked: Theme.call("", "exportBootSplash")
                }
                TypeText {
                    text: Theme.text("bootSplashHint")
                    color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                TypeText {
                    text: Shell.lookModified ? Theme.text("lookChangedHint") : Theme.text("lookKeepsHint")
                    color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                ControlButton {
                    objectName: "lookReset"
                    visible: Shell.lookBuiltin && Shell.lookModified
                    text: Theme.text("lookReset")
                    destructive: true
                    Layout.fillWidth: true
                    Layout.bottomMargin: 4
                    onClicked: Theme.call("looks", "resetBuiltin", [Shell.look], () => Theme.call("", "applyLook", [Shell.look]))
                }
            }
        }
    }

    // ---------------------------------------------------------------- fine tune
    Component {
        id: tuneTab
        ScrollView {
            contentWidth: availableWidth
            clip: true
            ColumnLayout {
                width: parent.width - 4
                spacing: 9

                SectionLabel { Layout.fillWidth: true; text: Theme.text("style") }
                GridLayout {
                    Layout.fillWidth: true
                    columns: root.width > 520 ? 5 : 3
                    columnSpacing: 6
                    rowSpacing: 6
                    Repeater {
                        model: ["hardline", "raster", "relay", "studio", "paper"]
                        delegate: ControlButton {
                            required property string modelData
                            objectName: "style-" + modelData
                            text: Theme.text("style_" + modelData)
                            selected: Shell.style === modelData
                            Layout.fillWidth: true
                            onClicked: Shell.style = modelData
                        }
                    }
                }

                SectionLabel { Layout.fillWidth: true; text: Theme.text("palette"); Layout.topMargin: 5 }
                GridLayout {
                    Layout.fillWidth: true
                    columns: 3
                    columnSpacing: 6
                    rowSpacing: 6
                    Repeater {
                        model: ["amber", "phosphor", "red", "graphite", "paper", "contrast"]
                        delegate: ControlButton {
                            required property string modelData
                            objectName: "palette-" + modelData
                            text: Theme.text("palette_" + modelData)
                            selected: Shell.palette === modelData
                            Layout.fillWidth: true
                            onClicked: Shell.palette = modelData
                        }
                    }
                }

                SectionLabel { Layout.fillWidth: true; text: Theme.text("intensity"); Layout.topMargin: 5 }
                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: 6
                    rowSpacing: 6
                    Repeater {
                        model: ["calm", "standard", "overdrive", "nightops"]
                        delegate: ControlButton {
                            required property string modelData
                            objectName: "intensity-" + modelData
                            selected: Shell.intensity === modelData
                            Layout.fillWidth: true
                            Layout.preferredHeight: Math.max(62, intensityText.implicitHeight + 14)
                            onClicked: Shell.intensity = modelData
                            contentItem: ColumnLayout {
                                id: intensityText
                                spacing: 1
                                TypeText {
                                    text: Theme.heading(Theme.text("intensity_" + modelData))
                                    font.family: Theme.mono; font.weight: Font.Bold
                                    color: Shell.intensity === modelData ? Theme.selectionInk : Theme.accent
                                    Layout.fillWidth: true
                                }
                                TypeText {
                                    text: Theme.text("intensityHint_" + modelData)
                                    font.pixelSize: Theme.small
                                    color: Shell.intensity === modelData ? Theme.selectionInk : Theme.muted
                                    wrapMode: Text.Wrap
                                    maximumLineCount: 2
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                            }
                        }
                    }
                }

                SectionLabel { Layout.fillWidth: true; text: Theme.text("language"); Layout.topMargin: 5 }
                RowLayout {
                    Layout.fillWidth: true
                    ControlButton { objectName: "language-en"; text: "English"; Layout.fillWidth: true; selected: Shell.language === "en"; onClicked: Shell.language = "en" }
                    ControlButton { objectName: "language-ru"; text: "Русский"; Layout.fillWidth: true; selected: Shell.language === "ru"; onClicked: Shell.language = "ru" }
                }

                SectionLabel { Layout.fillWidth: true; text: Theme.text("density"); Layout.topMargin: 5 }
                GridLayout {
                    Layout.fillWidth: true
                    columns: 4
                    columnSpacing: 6
                    Repeater {
                        model: [0, 720, 576, 480]
                        delegate: ControlButton {
                            required property int modelData
                            objectName: "density-" + modelData
                            text: modelData === 0 ? Theme.text("densityAuto") : "×" + String(1440 / modelData) + " · " + modelData
                            Layout.fillWidth: true
                            selected: Shell.logicalSize === modelData
                            onClicked: Shell.logicalSize = modelData
                        }
                    }
                }

                SectionLabel { Layout.fillWidth: true; text: Theme.text("fontSize"); detail: Math.round(Shell.textScale * 100) + "%"; Layout.topMargin: 5 }
                GridLayout {
                    Layout.fillWidth: true
                    columns: 5
                    columnSpacing: 6
                    Repeater {
                        model: [0.85, 1, 1.2, 1.5, 2]
                        delegate: ControlButton {
                            required property real modelData
                            objectName: "textScale-" + Math.round(modelData * 100)
                            text: Math.round(modelData * 100) + "%"
                            Layout.fillWidth: true
                            selected: Math.abs(Shell.textScale - modelData) < 0.04
                            onClicked: Shell.textScale = modelData
                        }
                    }
                }
                SettingSlider {
                    objectName: "textScaleSlider"
                    from: 0.85; to: 2; stepSize: 0.05
                    value: Shell.textScale
                    Layout.fillWidth: true
                    Accessible.name: Theme.text("fontSize")
                    onPressedChanged: if (!pressed) Shell.textScale = value
                }

                SectionLabel { Layout.fillWidth: true; text: Theme.text("effects"); Layout.topMargin: 5 }
                RowLayout {
                    Layout.fillWidth: true
                    ControlButton {
                        objectName: "texture"
                        text: Theme.text("texture") + " · " + Theme.text(Shell.texture ? "on" : "off")
                        Layout.fillWidth: true
                        selected: Shell.texture
                        onClicked: Shell.texture = !Shell.texture
                    }
                    ControlButton {
                        objectName: "motion"
                        text: Theme.text("motion") + " · " + Theme.text(Shell.motion ? "on" : "off")
                        Layout.fillWidth: true
                        selected: Shell.motion
                        onClicked: Shell.motion = !Shell.motion
                    }
                }
                ControlButton {
                    objectName: "flicker"
                    text: Theme.text("flicker") + " · " + Theme.text("flicker_" + Shell.flicker)
                    Layout.fillWidth: true
                    selected: Shell.flicker === "always"
                    enabled: Shell.texture && Shell.motion
                    onClicked: Shell.flicker = Shell.flicker === "always" ? "touch" : "always"
                }
                TypeText {
                    text: Theme.text("flickerHint")
                    color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true
                }
                TypeText {
                    text: Theme.text("effectsHint")
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.muted
                    font.pixelSize: Theme.small
                }
                ControlButton {
                    objectName: "editFavorites"
                    text: Theme.text("editFavorites") + " / Ctrl+Shift+P"
                    Layout.fillWidth: true
                    onClicked: Shell.editFavorite(Shell.favoriteSlot)
                }
                ControlButton {
                    text: Theme.text("shortcuts") + " / F10"
                    Layout.fillWidth: true
                    onClicked: root.helpRequested()
                }
                TypeText {
                    text: Theme.text("themeHint")
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.muted
                    font.pixelSize: Theme.small
                    Layout.bottomMargin: 4
                }
            }
        }
    }

    // ---------------------------------------------------------------- automatic
    Component {
        id: autoTab
        ScrollView {
            contentWidth: availableWidth
            clip: true
            ColumnLayout {
                width: parent.width - 4
                spacing: 9
                readonly property var a: Shell.adaptive
                TypeText {
                    text: Theme.text("adaptiveHint")
                    color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                SectionLabel { Layout.fillWidth: true; text: Theme.text("adaptiveSun"); detail: parent.a.sensor ? Math.round(parent.a.lux) + " lx" : "" }
                ControlButton {
                    objectName: "adaptive-sun"
                    text: Theme.text("adaptiveSunToggle") + " · " + Theme.text(parent.a.sun ? "on" : "off")
                    selected: parent.a.sun === true
                    Layout.fillWidth: true
                    onClicked: Shell.setAdaptive("sun", !parent.a.sun)
                }
                SettingChoice {
                    visible: parent.a.sun === true
                    Layout.fillWidth: true
                    model: Shell.looks.all
                    textRole: "name"
                    currentIndex: Shell.looks.all.findIndex(l => l.id === parent.a.sunLook)
                    onActivated: index => Shell.setAdaptive("sunLook", Shell.looks.all[index].id)
                    Accessible.name: Theme.text("adaptiveSun")
                }
                TypeText {
                    text: Theme.text(Shell.powerManager.autoBrightnessAvailable ? "adaptiveSunHint" : "adaptiveNoSensor")
                    color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                SectionLabel { Layout.fillWidth: true; text: Theme.text("adaptiveNight"); Layout.topMargin: 4
                               detail: parent.a.sunset ? "☼ " + parent.a.sunrise + " · ☾ " + parent.a.sunset : "" }
                ControlButton {
                    objectName: "adaptive-night"
                    text: Theme.text("adaptiveNightToggle") + " · " + Theme.text(parent.a.night ? "on" : "off")
                    selected: parent.a.night === true
                    Layout.fillWidth: true
                    onClicked: Shell.setAdaptive("night", !parent.a.night)
                }
                SettingChoice {
                    visible: parent.a.night === true
                    Layout.fillWidth: true
                    model: Shell.looks.all
                    textRole: "name"
                    currentIndex: Shell.looks.all.findIndex(l => l.id === parent.a.nightLook)
                    onActivated: index => Shell.setAdaptive("nightLook", Shell.looks.all[index].id)
                    Accessible.name: Theme.text("adaptiveNight")
                }
                TypeText {
                    text: parent.a.located ? Theme.text("adaptiveNightHint") : Theme.text("adaptiveNoPlace")
                    color: parent.a.located ? Theme.muted : Theme.warning
                    font.pixelSize: Theme.small; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                    TapHandler { enabled: !parent.parent.a.located; onTapped: Shell.openSettingsSection("locale") }
                }
                TypeText {
                    visible: !!parent.a.active
                    text: Theme.text("adaptiveActive").arg(root.lookTitle(parent.a.active === "sun" ? parent.a.sunLook : parent.a.nightLook))
                    color: Theme.accent; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                SectionLabel { Layout.fillWidth: true; text: Theme.text("infoEffects"); Layout.topMargin: 4 }
                ControlButton {
                    objectName: "infoEffects"
                    text: Theme.text("infoEffectsToggle") + " · " + Theme.text(Shell.infoEffects ? "on" : "off")
                    selected: Shell.infoEffects
                    Layout.fillWidth: true
                    onClicked: Shell.infoEffects = !Shell.infoEffects
                }
                TypeText {
                    text: Theme.text("infoEffectsHint")
                    color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                    Layout.bottomMargin: 4
                }
            }
        }
    }

    // ---------------------------------------------------------------- sub-pages
    Component { id: labelsPage; LabelEditor {} }
    Component { id: wallpaperPage; WallpaperPicker { onChosen: root.page = "" } }
    Component {
        id: importPage
        ColumnLayout {
            spacing: 8
            property var files: []
            Component.onCompleted: Theme.call("", "lookFiles", [], v => files = v || [])
            TypeText {
                text: files.length ? Theme.text("lookImportHint") : Theme.text("lookImportNone")
                color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            ListView {
                id: fileList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 4
                model: parent.files
                delegate: ControlButton {
                    required property var modelData
                    width: fileList.width
                    text: modelData.name + "  ·  ~/" + modelData.folder
                    onClicked: {
                        Theme.call("", "importLook", [modelData.path], id => {
                            if (!id || !id.length) return;
                            Theme.call("", "applyLook", [id]);
                            root.page = ""; root.tab = "looks";
                        });
                    }
                }
            }
        }
    }

    // a look's actions: copy, export, rename, reset, delete
    GlitchPopup {
        id: lookMenu
        objectName: "lookMenu"
        parent: root
        anchors.centerIn: parent
        width: Math.min(340, root.width - 20)
        height: lookActions.implicitHeight + padding * 2
        modal: true
        focus: true
        padding: 16
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        readonly property var entry: Shell.looks.all.find(l => l.id === root.menuLook) || ({})
        readonly property bool builtin: entry.builtin === true
        Column {
            id: lookActions
            width: parent.width
            spacing: 8
            TypeText { text: root.lookTitle(root.menuLook); width: parent.width; font.family: Theme.display; font.bold: true }
            ControlButton {
                objectName: "lookMenuApply"
                text: Theme.text("lookApply"); width: parent.width
                onClicked: { Theme.call("", "applyLook", [root.menuLook]); lookMenu.close(); }
            }
            ControlButton {
                objectName: "lookMenuCopy"
                text: Theme.text("lookCopy"); width: parent.width
                onClicked: { Theme.call("looks", "duplicate", [root.menuLook, root.lookTitle(root.menuLook) + " · " + Theme.text("lookCopySuffix")]); lookMenu.close(); }
            }
            ControlButton {
                objectName: "lookMenuExport"
                text: Theme.text("lookExport"); width: parent.width
                onClicked: { Theme.call("", "exportLook", [root.menuLook]); lookMenu.close(); }
            }
            ControlButton {
                visible: !lookMenu.builtin
                text: Theme.text("lookRename"); width: parent.width
                onClicked: { nameField.text = root.lookTitle(root.menuLook); nameDialog.renaming = root.menuLook; lookMenu.close(); nameDialog.open(); }
            }
            ControlButton {
                visible: lookMenu.builtin && lookMenu.entry.modified === true
                text: Theme.text("lookReset"); width: parent.width; destructive: true
                onClicked: {
                    const id = root.menuLook;
                    Theme.call("looks", "resetBuiltin", [id], () => { if (Shell.look === id) Theme.call("", "applyLook", [id]); });
                    lookMenu.close();
                }
            }
            ControlButton {
                objectName: "lookMenuDelete"
                visible: !lookMenu.builtin
                text: Theme.text("lookDelete"); width: parent.width; destructive: true
                onClicked: { Theme.call("", "deleteLook", [root.menuLook]); lookMenu.close(); }
            }
            ControlButton { text: Theme.text("cancel"); width: parent.width; onClicked: lookMenu.close() }
        }
        background: PanelFrame { ink: Theme.accent; fill: Theme.bg }
    }

    // a name for a new own look (or a renamed one)
    GlitchPopup {
        id: nameDialog
        objectName: "lookNameDialog"
        property string renaming: ""
        parent: root
        anchors.centerIn: parent
        width: Math.min(380, root.width - 20)
        height: nameColumn.implicitHeight + padding * 2
        modal: true
        focus: true
        padding: 16
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        onOpened: nameField.forceActiveFocus()
        onClosed: renaming = ""
        function accept() {
            if (!nameField.text.trim().length) return;
            if (renaming.length) Theme.call("looks", "rename", [renaming, nameField.text]);
            else Theme.call("", "saveLookAs", [nameField.text]);
            close();
        }
        Column {
            id: nameColumn
            width: parent.width
            spacing: 8
            TypeText { text: Theme.text(nameDialog.renaming.length ? "lookRename" : "lookSaveAs"); width: parent.width; font.family: Theme.display; font.bold: true }
            SettingInput {
                id: nameField
                objectName: "lookName"
                width: parent.width
                maximumLength: 64
                placeholderText: Theme.text("lookNamePlaceholder")
                Accessible.name: placeholderText
                onAccepted: nameDialog.accept()
            }
            Row {
                width: parent.width
                spacing: 6
                ControlButton { text: Theme.text("cancel"); width: (parent.width - 6) / 2; onClicked: nameDialog.close() }
                ControlButton { objectName: "lookNameSave"; text: Theme.text("save"); selected: true; width: (parent.width - 6) / 2; onClicked: nameDialog.accept() }
            }
        }
        background: PanelFrame { ink: Theme.accent; fill: Theme.bg }
    }
}
