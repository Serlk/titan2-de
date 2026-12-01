import QtQuick
pragma Singleton

QtObject {
    id: theme
    // the intensity (Shell.intensity): quiet — transitions only fade, no decoding noise;
    // the texture is a whisper in calm and night ops; overdrive pushes the tear further
    readonly property bool quiet: !Shell.motion || Shell.intensity === "calm" || Shell.intensity === "nightops"
    readonly property real textureLevel: Shell.intensity === "calm" ? 0.35 : Shell.intensity === "nightops" ? 0.2 : 1
    readonly property real tearLevel: Shell.intensity === "overdrive" ? 1.25 : 1
    readonly property color bg: Shell.theme.bg || "#0a100b"
    readonly property color surface: Shell.theme.surface || "#172015"
    readonly property color ink: Shell.theme.ink || "#d8e3c9"
    readonly property color muted: Shell.theme.muted || "#9bac8c"
    readonly property color accent: Shell.theme.accent || "#b5dc7e"
    readonly property color line: Shell.theme.line || "#3e5032"
    readonly property color selected: Shell.theme.selected || "#b5dc7e"
    readonly property color selectionInk: Shell.theme.onSelected || "#10170b"
    readonly property color danger: Shell.theme.danger || "#f09576"
    readonly property color success: Shell.theme.success || accent
    readonly property color warning: Shell.theme.warning || muted
    readonly property color info: Shell.theme.info || accent
    readonly property color disabled: Shell.theme.disabled || muted
    // a light palette (paper): shadows and glows turn dark, flashes stay soft
    readonly property bool light: Shell.theme.light === true
    readonly property string body: Shell.style === "raster" ? "DejaVu Sans Mono" : "DejaVu Sans"
    readonly property string mono: "DejaVu Sans Mono"
    readonly property string display: Shell.style === "raster" ? mono
                                    : Shell.style === "paper" ? "DejaVu Serif"
                                    : (Shell.language === "ru" || Shell.style === "studio" ? "DejaVu Sans" : "Oxanium")
    // the look's captions: letter spacing, and heading() for the text itself
    readonly property real headingSpacing: Shell.heading && Shell.heading.spacing !== undefined ? Shell.heading.spacing : 0.6
    // "Sentence" for a caption the catalog wrote in capitals: short Latin words (VPN, SIM, USB)
    // stay, unless they are plain English words (THE, OFF); short Russian words (В, ПРИ) are words
    readonly property var plainShortWords: ["A", "AN", "THE", "OF", "OFF", "ON", "TO", "IN", "AT", "BY", "FOR", "AND", "OR",
        "IS", "IT", "UP", "OUT", "ALL", "NEW", "VIA", "PER", "MY", "NO", "NOT", "ANY", "ONE", "TWO", "YOU"]
    function sentence(t) {
        if (t !== t.toUpperCase() || t === t.toLowerCase()) return t;
        let first = true;
        return t.split(" ").map(w => {
            const letters = w.replace(/[^A-Za-zА-Яа-яЁё]/g, "");
            if (!letters.length) return w;
            if (letters.length <= 3 && /^[A-Z]+$/.test(letters) && plainShortWords.indexOf(letters) < 0) {
                first = false;      // an acronym, at the start too (IP & DNS)
                return w;
            }
            const lower = w.toLowerCase();
            const out = first ? lower.charAt(0).toUpperCase() + lower.slice(1) : lower;
            first = false;
            return out;
        }).join(" ");
    }
    function heading(t) {
        if (t === undefined || t === null) return "";
        t = String(t);
        if (!t.length) return t;
        const h = Shell.heading || ({});
        const c = h["case"] || "upper";
        let s = c === "upper" ? t.toUpperCase()
              : c === "lower" ? t.toLowerCase()
              : c === "title" ? sentence(t).split(" ").map(w => w.length > 3 || /^[a-zа-яё]/.test(w) ? w.charAt(0).toUpperCase() + w.slice(1) : w).join(" ")
              : sentence(t);
        const decor = h.decor === "auto" || !h.decor ? (Shell.style === "raster" ? "brackets" : "none") : h.decor;
        switch (decor) {
        case "slashes": return "// " + s;
        case "brackets": return "[ " + s + " ]";
        case "chevron": return "> " + s;
        case "underscore": return s + "_";
        case "hash": return "# " + s;
        case "dots": return "· " + s + " ·";
        case "angle": return "‹ " + s + " ›";
        default: return s;
        }
    }
    // the signal shader's treatment by style: 0 hardline, 1 raster, 2 relay, 3 the quiet ones
    readonly property real treatment: Shell.style === "raster" ? 1 : Shell.style === "relay" ? 2
                                    : Shell.style === "studio" || Shell.style === "paper" ? 3 : 0
    readonly property real scale: Shell.textScale
    readonly property real small: 10.5 * scale
    readonly property real normal: 13 * scale
    readonly property real title: 15 * scale
    readonly property int duration: Shell.motion ? 130 : 0
    readonly property int touchTarget: Shell.largeTargets === true ? 56 : 44

    // a phone-layer error: a key ("errLineBusy"), "key|detail", or ModemManager's own text
    function message(e) {
        if (!e) return "";
        const i = e.indexOf("|");
        return i < 0 ? text(e) : text(e.slice(0, i)) + ": " + e.slice(i + 1);
    }
    // a SIM's color: the user's, else the accent; the choices offered in settings
    readonly property var simColors: ["", "#e3b04f", "#5fb3e6", "#e8776d", "#8fd16f", "#c48be3"]
    function simColor(c) { return c && c.length ? c : accent; }

    // a string of the catalog (the look's own name for it, when it has one); a key with an
    // empty text (a look that hides a label) gives "", an unknown key itself
    // dates and times in the shell's language (Qt.formatDate alone follows the system locale)
    readonly property var locale: Qt.locale(Shell.language === "ru" ? "ru_RU" : "en_US")
    function date(value, format) { return value ? locale.toString(new Date(value), format) : ""; }
    function text(key) {
        const v = Shell.strings[key];
        return v !== undefined && v !== null ? v : key;
    }


    // A call to the shell whose answer is wanted: done(value). In the shell at once; in the
    // settings program (its Shell a remote copy, whose methods cannot return a value) through
    // Shell.request, the answer coming with Shell.replied. target: "" (the shell) or one of its
    // objects by name ("looks", "hotspot", "hardware", "fingerprint"). Every method with a
    // result that a settings page calls goes through here, its result wanted or not.
    // (the settings program alone has SettingsLines)
    readonly property bool remote: typeof SettingsLines !== "undefined" && SettingsLines !== null
    // the SIM lines (objects with their own actions): the shell's own, or in the settings
    // program its remote copies (SettingsLines, src/settingsapp.cpp)
    readonly property var simLines: remote ? SettingsLines.lines : (Shell.modem ? Shell.modem.lines : [])
    property int callSerial: 0
    property var callsPending: ({})
    function call(target, method, args, done) {
        args = args || [];
        if (!remote) {
            const object = target.length ? Shell[target] : Shell;
            const value = object[method].apply(object, args);
            if (done) done(value);
            return;
        }
        const token = String(++callSerial);
        if (done) callsPending[token] = done;
        Shell.request(target, method, args, token);
    }
    property Connections replies: Connections {
        target: theme.remote ? Shell : null
        function onReplied(token, value) {
            const done = theme.callsPending[token];
            if (!done) return;
            delete theme.callsPending[token];
            done(value);
        }
    }
}
