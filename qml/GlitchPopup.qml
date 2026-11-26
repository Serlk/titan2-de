import QtQuick
import QtQuick.Controls

// Popups switch on like a CRT, not fade: the scan beam draws them in through a torn signal
// with a hard flicker and a slight overshoot; going out they tear and drop in two steps.
// In the quiet intensities (calm, night ops) they just fade. Without "motion" the steps take no
// time (a transition switched off with `enabled` would leave a closed popup visible and modal).
Popup {
    id: popup
    property bool event: false            // a call, the power menu: the full tear (standard budget)
    readonly property real step: Shell.motion ? 1 : 0
    readonly property real crt: Shell.motion && !Theme.quiet ? 1 : 0   // the flicker and the overshoot
    // the whole popup (frame and content) is acquired by the scan beam as it switches on
    Glitch { id: acquire; event: popup.event; target: popup.contentItem ? popup.contentItem.parent : null; duration: 380 }
    onAboutToShow: acquire.enter()
    onAboutToHide: acquire.hit()
    enter: Transition {
        SequentialAnimation {
            PropertyAction { property: "opacity"; value: popup.step ? 0 : 1 }
            PropertyAction { property: "scale"; value: popup.crt ? 1.035 : 1 }
            NumberAnimation { property: "opacity"; to: 1; duration: 35 * popup.crt }
            NumberAnimation { property: "opacity"; to: popup.crt ? 0.2 : 0; duration: 30 * popup.crt }
            ParallelAnimation {
                NumberAnimation { property: "opacity"; to: 1; duration: popup.crt ? 70 : 160 * popup.step }
                NumberAnimation { property: "scale"; to: 1; duration: 140 * popup.step; easing.type: Easing.OutExpo }
            }
        }
    }
    exit: Transition {
        SequentialAnimation {
            NumberAnimation { property: "opacity"; to: popup.crt ? 0.35 : 0.5; duration: 40 * popup.step }
            PropertyAction { property: "opacity"; value: popup.crt ? 0.7 : 0.5 }
            NumberAnimation { property: "opacity"; to: 0; duration: (popup.crt ? 60 : 90) * popup.step }
        }
    }
}
