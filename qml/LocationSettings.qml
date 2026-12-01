import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Location: the shell's own use of the position (the weather, the sunset), and the satellite
// receiver through the device's GNSS service (Shell.gnss): its state, the satellites (a table by
// system and a sky map), the A-GPS files, the time. Nothing here switches the receiver on: it runs
// only while a program asks for the position, and the page says so instead of waiting.
FocusScope {
    id: root
    readonly property var gnss: Shell.gnss
    readonly property var s: gnss.state || ({})
    readonly property bool on: gnss.available && s.ReceiverState !== undefined && s.ReceiverState !== "off"
    property bool developer: false
    property bool confirmCold: false
    Component.onCompleted: gnss.clearMessage()

    function stamp(seconds) { return seconds > 0 ? Theme.date(seconds * 1000, "d MMM HH:mm") : "—"; }
    function stateLine() {
        if (!gnss.available) return Theme.text("gnssUnavailable");
        if (s.ServiceRunning === false) return Theme.text("gnssNotRunning");
        if (s.ReceiverState === "searching") return Theme.text("gnssSearching").arg(s.SatellitesWithSignal || 0);
        if (s.ReceiverState === "fix") {
            const accuracy = s.LastFix ? s.LastFix.accuracy : -1;
            return accuracy >= 0 ? Theme.text("gnssFix").arg(Math.round(accuracy)) : Theme.text("gnssFixNoAccuracy");
        }
        return Theme.text("gnssOff");
    }
    function listeners() {
        return (s.Clients || []).map(c => c.name).filter((n, i, all) => n && all.indexOf(n) === i).join(", ");
    }
    function fileLine(f) {
        if (!f.valid) return Theme.text("gnssAgpsMissing").arg(f.name);
        const window = f.until > 0 ? Theme.text("gnssAgpsUntil").arg(stamp(f.until)) : Theme.text("gnssAgpsNoWindow");
        return f.name + " — " + window + " · " + Theme.text("gnssAgpsFetched").arg(stamp(f.fetched));
    }
    function fetchLine() {
        const f = s.AgpsLastFetch;
        if (!f || !(f.time > 0)) return Theme.text("gnssAgpsNever");
        const result = Theme.text("gnssFetch_" + f.result);
        return Theme.text("gnssAgpsLast").arg(stamp(f.time)) + " · " + (result.startsWith("gnssFetch_") ? f.result : result)
               + (f.result === "failed" && f.text ? " — " + f.text : "");
    }

    ScrollView {
        id: scroll
        objectName: "locationScroll"
        anchors.fill: parent
        contentWidth: availableWidth
        clip: true

        ColumnLayout {
            width: scroll.availableWidth
            spacing: 9

            // the shell's own use: the weather and the sunset follow where the phone is
            ControlButton {
                objectName: "location-use"
                text: Theme.text("locationUse")
                selected: Shell.location.enabled
                enabled: Shell.location.available || Shell.location.enabled
                Layout.fillWidth: true
                onClicked: Shell.location.setEnabled(!Shell.location.enabled)
            }
            TypeText {
                text: Theme.text("locationUseHint")
                color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                Layout.fillWidth: true
            }

            // the receiver
            SectionLabel { text: Theme.text("gnssReceiver"); Layout.fillWidth: true }
            TypeText {
                objectName: "gnss-state"
                text: root.stateLine()
                color: root.on ? Theme.accent : Theme.muted
                font.family: Theme.mono
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            TypeText {
                visible: root.on && root.s.TTFF > 0
                text: Theme.text("gnssTtff").arg(Number(root.s.TTFF || 0).toFixed(1))
                color: Theme.muted; font.pixelSize: Theme.small
                Layout.fillWidth: true
            }
            TypeText {
                objectName: "gnss-listeners"
                visible: root.on && root.listeners().length > 0
                text: Theme.text("gnssListeners").arg(root.listeners())
                color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            TypeText {
                visible: root.gnss.available && !root.on
                text: Theme.text("gnssOffHint")
                color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                Layout.fillWidth: true
            }

            // the satellites: by system, and where they are in the sky
            SectionLabel { visible: root.gnss.available; text: Theme.text("gnssSatellites"); Layout.fillWidth: true }
            TypeText {
                visible: root.gnss.available && !root.on
                text: Theme.text("gnssSatellitesOff")
                color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            GridLayout {
                objectName: "gnss-constellations"
                visible: root.on && (root.s.Constellations || []).length > 0
                columns: 4
                columnSpacing: 12
                rowSpacing: 3
                Layout.fillWidth: true
                Repeater {
                    model: ["gnssSystem", "gnssInView", "gnssWithSignal", "gnssUsed"]
                    delegate: TypeText {
                        required property var modelData
                        required property int index
                        text: Theme.text(modelData)
                        color: Theme.muted; font.pixelSize: Theme.small
                        Layout.fillWidth: index === 0
                    }
                }
                Repeater {
                    model: (root.s.Constellations || []).reduce((cells, c) => cells.concat([c.name, c.inView, c.withSignal, c.used]), [])
                    delegate: TypeText {
                        required property var modelData
                        required property int index
                        text: String(modelData)
                        font.family: Theme.mono; font.pixelSize: Theme.small
                        color: index % 4 === 3 && modelData > 0 ? Theme.accent : Theme.ink
                        Layout.fillWidth: index % 4 === 0
                    }
                }
            }
            Canvas {
                id: sky
                objectName: "gnss-sky"
                visible: root.on && (root.s.Satellites || []).length > 0
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(width, 260)
                readonly property var satellites: root.s.Satellites || []
                onSatellitesChanged: requestPaint()
                onWidthChanged: requestPaint()
                onPaint: {
                    const ctx = getContext("2d");
                    ctx.reset();
                    const r = Math.min(width, height) / 2 - 10, cx = width / 2, cy = height / 2;
                    ctx.strokeStyle = Theme.line;
                    ctx.lineWidth = 1;
                    for (const ring of [1, 2 / 3, 1 / 3]) { ctx.beginPath(); ctx.arc(cx, cy, r * ring, 0, 2 * Math.PI); ctx.stroke(); }
                    ctx.beginPath(); ctx.moveTo(cx - r, cy); ctx.lineTo(cx + r, cy); ctx.moveTo(cx, cy - r); ctx.lineTo(cx, cy + r); ctx.stroke();
                    for (const sat of satellites) {
                        // azimuth from north, clockwise; the horizon at the edge, the zenith at the centre
                        const d = r * (90 - Math.max(0, Math.min(90, sat.elevation))) / 90, a = sat.azimuth * Math.PI / 180;
                        const x = cx + d * Math.sin(a), y = cy - d * Math.cos(a);
                        ctx.beginPath();
                        ctx.arc(x, y, sat.used ? 4.5 : sat.cn0 > 0 ? 3.5 : 2, 0, 2 * Math.PI);
                        if (sat.used) { ctx.fillStyle = Theme.accent; ctx.fill(); }
                        else if (sat.cn0 > 0) { ctx.strokeStyle = Theme.ink; ctx.stroke(); }
                        else { ctx.fillStyle = Theme.line; ctx.fill(); }
                    }
                }
                TypeText {      // north, at the top of the outer ring
                    text: Theme.text("gnssNorth")
                    color: Theme.muted; font.family: Theme.mono; font.pixelSize: Theme.small
                    x: sky.width / 2 + 4
                    y: sky.height / 2 - (Math.min(sky.width, sky.height) / 2 - 10) + 1
                }
            }
            TypeText {
                visible: sky.visible
                text: Theme.text("gnssSkyLegend")
                color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                Layout.fillWidth: true
            }

            // A-GPS: the help files that make the first fix fast
            SectionLabel { visible: root.gnss.available; text: Theme.text("gnssAgps"); Layout.fillWidth: true }
            Repeater {
                model: root.gnss.available ? (root.s.AgpsFiles || []) : []
                delegate: TypeText {
                    required property var modelData
                    objectName: "gnss-agps-" + modelData.name
                    text: root.fileLine(modelData)
                    color: modelData.valid ? Theme.ink : Theme.danger
                    font.pixelSize: Theme.small; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
            }
            TypeText {
                visible: root.gnss.available
                text: root.fetchLine()
                color: root.s.AgpsLastFetch && root.s.AgpsLastFetch.result === "failed" ? Theme.danger : Theme.muted
                font.pixelSize: Theme.small; wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            ControlButton {
                objectName: "gnss-agps-refresh"
                visible: root.gnss.available
                text: Theme.text("gnssAgpsRefresh")
                enabled: !root.gnss.busy
                Layout.fillWidth: true
                onClicked: root.gnss.refreshAgps()
            }
            ControlButton {
                objectName: "gnss-agps-mobile"
                visible: root.gnss.available
                text: Theme.text("gnssAgpsMobile")
                selected: root.s.AgpsOverMobile === true
                enabled: !root.gnss.busy
                Layout.fillWidth: true
                onClicked: root.gnss.setAgpsOverMobile(!(root.s.AgpsOverMobile === true))
            }
            TypeText {
                visible: root.gnss.available
                text: Theme.text("gnssAgpsMobileHint")
                color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            TypeText {
                visible: root.gnss.available
                text: Theme.text(root.s.TimeSynced ? "gnssTimeSynced" : "gnssTimeNotSynced")
                color: root.s.TimeSynced ? Theme.muted : Theme.warning
                font.pixelSize: Theme.small; wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            TypeText {
                visible: root.gnss.message.length > 0
                text: Theme.text(root.gnss.message)
                color: ["settingsPermission", "settingsActionFailed", "gnssNotRunning"].includes(root.gnss.message) ? Theme.danger : Theme.accent
                font.pixelSize: Theme.small; wrapMode: Text.Wrap
                Layout.fillWidth: true
            }

            // for developers: the engine, and the restarts
            ControlButton {
                objectName: "gnss-developer"
                visible: root.gnss.available
                text: Theme.text("gnssDeveloper")
                selected: root.developer
                Layout.fillWidth: true
                onClicked: { root.developer = !root.developer; root.confirmCold = false; }
            }
            TypeText {
                visible: root.developer && root.gnss.available
                text: [Theme.text("gnssChip") + ": " + (root.s.Chip || "—"),
                       Theme.text("gnssEngine") + ": " + (root.s.EngineVersion || "—"),
                       Theme.text("gnssMode") + ": " + (root.s.Mode || "—"),
                       Theme.text(root.s.CoclockCalibrated ? "gnssCoclockOk" : "gnssCoclockMissing")].join("\n")
                font.family: Theme.mono; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                color: root.s.CoclockCalibrated ? Theme.muted : Theme.warning
                Layout.fillWidth: true
            }
            RowLayout {
                visible: root.developer && root.gnss.available
                Layout.fillWidth: true
                ControlButton {
                    objectName: "gnss-start-hot"
                    text: Theme.text("gnssHotStart")
                    enabled: !root.gnss.busy
                    Layout.fillWidth: true
                    onClicked: { root.confirmCold = false; root.gnss.deleteAidingData("hot"); }
                }
                ControlButton {
                    objectName: "gnss-start-warm"
                    text: Theme.text("gnssWarmStart")
                    enabled: !root.gnss.busy
                    Layout.fillWidth: true
                    onClicked: { root.confirmCold = false; root.gnss.deleteAidingData("warm"); }
                }
                ControlButton {
                    objectName: "gnss-start-cold"
                    // the first fix takes minutes after it: a second press to mean it
                    text: Theme.text(root.confirmCold ? "gnssColdConfirm" : "gnssColdStart")
                    selected: root.confirmCold
                    enabled: !root.gnss.busy
                    Layout.fillWidth: true
                    onClicked: {
                        if (!root.confirmCold) { root.confirmCold = true; return; }
                        root.confirmCold = false;
                        root.gnss.deleteAidingData("cold");
                    }
                }
            }
            TypeText {
                visible: root.developer && root.gnss.available
                text: Theme.text("gnssStartsHint")
                color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Item { Layout.preferredHeight: 12 }
        }
    }
}
