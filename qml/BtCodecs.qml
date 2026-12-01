import QtQuick
import QtQuick.Layouts

// A connected headset's music codec (BT-CODECS-for-DE.md): what plays — "LDAC · 48 kHz ·
// 330–990 kbit/s" with HD or HD · Hi-Res —, whether it takes calls, the choice ("Auto" first,
// then the codecs it offers) and LDAC's quality. In a call or while its microphone records
// (HFP) it says so and the choice waits. Shell.btAudio (PipeWire's profiles; t2-bt-codec's
// details when the system has it).
ColumnLayout {
    id: block
    property string address: ""
    readonly property var info: (Shell.btAudio && Shell.btAudio.devices ? Shell.btAudio.devices[address.toUpperCase()] : undefined) || ({})
    readonly property bool known: !!info.name || (info.codecs || []).length > 0
    readonly property bool switching: Shell.btAudio && Shell.btAudio.pending === address.toUpperCase()
    function kbit(n) { return n >= 1000 ? (n / 1000).toLocaleString(Qt.locale(), "f", n % 1000 ? 1 : 0) + " " + Theme.text("mbitS") : n + " " + Theme.text("kbitS"); }
    spacing: 6
    visible: known

    // what plays now
    RowLayout {
        Layout.fillWidth: true
        spacing: 6
        TypeText {
            objectName: "btCodecLine"
            text: !block.info.music ? Theme.text("btCodecCall")
                  : [block.info.label || "?",
                     block.info.rate > 0 ? (block.info.rate / 1000).toLocaleString(Qt.locale(), "f", block.info.rate % 1000 ? 1 : 0) + " " + Theme.text("kHz") : "",
                     block.info.bitrate > 0 ? (block.info.bitrateMin > 0 && block.info.bitrateMin !== block.info.bitrate
                                                ? block.info.bitrateMin + "–" + block.kbit(block.info.bitrate) : block.kbit(block.info.bitrate)) : ""]
                    .filter(s => s.length).join(" · ")
            font.family: Theme.mono
            font.pixelSize: Theme.small
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        // HD: any codec better than plain SBC; Hi-Res: 24 bit at 500 kbit/s or more — of this stream
        Repeater {
            model: block.info.music ? (block.info.klass === "hires" ? ["HD", "Hi-Res"] : block.info.klass === "hd" ? ["HD"] : []) : []
            delegate: PanelFrame {
                required property string modelData
                implicitWidth: badge.implicitWidth + 10
                implicitHeight: badge.implicitHeight + 4
                role: "focus"
                ink: Theme.accent
                fill: "transparent"
                TypeText { id: badge; anchors.centerIn: parent; text: modelData; color: Theme.accent; font.family: Theme.mono; font.pixelSize: Theme.small; font.bold: true }
            }
        }
    }
    TypeText {
        visible: !!block.info.calls
        text: Theme.text("btCallsSupported")
        color: Theme.muted
        font.pixelSize: Theme.small
        Layout.fillWidth: true
    }
    // the choice: Auto, then the codecs this headset offers; remembered for it by WirePlumber
    Flow {
        objectName: "btCodecChoice"
        visible: (block.info.codecs || []).length > 1
        spacing: 6
        Layout.fillWidth: true
        ControlButton {
            objectName: "btCodec-auto"
            text: Theme.text("btCodecAuto")
            enabled: !!block.info.music && !block.switching
            working: block.switching
            onClicked: Shell.btAudio.setCodec(block.address, "auto")
        }
        Repeater {
            model: block.info.codecs || []
            delegate: ControlButton {
                required property var modelData
                objectName: "btCodec-" + modelData.codec
                text: modelData.label + (modelData.best ? " ★" : "")
                selected: !!modelData.active && !!block.info.music
                enabled: !!block.info.music && !block.switching
                Accessible.name: modelData.label + (modelData.best ? " · " + Theme.text("btCodecBest") : "")
                onClicked: Shell.btAudio.setCodec(block.address, modelData.codec)
            }
        }
    }
    // LDAC: its bit rate (auto by the link, or fixed)
    RowLayout {
        visible: !!block.info.music && block.info.codec === "ldac" && !!(Shell.btAudio && Shell.btAudio.detailed)
        Layout.fillWidth: true
        TypeText { text: "LDAC"; color: Theme.muted; font.pixelSize: Theme.small }
        Repeater {
            model: [{key: "auto", label: Theme.text("btLdacAuto")}, {key: "hq", label: "990"}, {key: "sq", label: "660"}, {key: "mq", label: "330"}]
            delegate: ControlButton {
                required property var modelData
                objectName: "btLdac-" + modelData.key
                text: modelData.label
                selected: (block.info.ldac || "auto") === modelData.key
                Layout.fillWidth: true
                onClicked: Shell.btAudio.setLdac(block.address, modelData.key)
            }
        }
    }
    TypeText {
        visible: !!block.info.music && block.info.codec === "ldac" && block.info.ldac === "hq"
        text: Theme.text("btLdac990Hint")
        color: Theme.warning
        font.pixelSize: Theme.small
        wrapMode: Text.Wrap
        Layout.fillWidth: true
    }
    TypeText {
        visible: (block.info.codecs || []).length > 0 && !!block.info.music
        text: Theme.text("btCodecMissingHint")
        color: Theme.muted
        font.pixelSize: Theme.small
        wrapMode: Text.Wrap
        Layout.fillWidth: true
    }
}
