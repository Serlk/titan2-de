import QtQuick
import QtQuick.Shapes

Item {
    id: icon
    property string name: "app"
    property color color: Theme.ink
    width: 22
    height: 22
    Shape {
        anchors.fill: parent
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeColor: icon.color
            strokeWidth: 1.4
            fillColor: "transparent"
            capStyle: ShapePath.SquareCap
            joinStyle: ShapePath.MiterJoin
            PathSvg {
                path: {
                    switch (icon.name) {
                    case "wifi":
                        return "M2 7 Q11 -1 20 7 M5 11 Q11 5 17 11 M8 15 Q11 12 14 15 M10 19 L12 19";
                    case "sim":
                        return "M5 2 L14 2 L18 6 L18 20 L4 20 L4 3 Z M7 10 L15 10 L15 17 L7 17 Z M11 10 L11 17";
                    case "camera":
                        return "M2 7 L7 7 L9 4 L13 4 L15 7 L20 7 L20 18 L2 18 Z M14 12.5 A3 3 0 1 0 8 12.5 A3 3 0 1 0 14 12.5";
                    case "headphones":
                        return "M3 15 L3 11 A8 8 0 0 1 19 11 L19 15 M3 13 L7 13 L7 19 L3 19 Z M19 13 L15 13 L15 19 L19 19 Z";
                    case "bluetooth":
                        return "M7 6 L16 15 L11 20 L11 2 L16 7 L7 16";
                    case "shield":
                        return "M11 2 L20 6 L18 15 L11 21 L4 15 L2 6 Z M7 11 L10 14 L16 8";
                    case "audio":
                        return "M2 8 L6 8 L12 3 L12 19 L6 14 L2 14 Z M15 7 Q20 11 15 15 M18 3 Q26 11 18 19";
                    case "display":
                        return "M2 3 L20 3 L20 16 L2 16 Z M7 20 L15 20 M11 16 L11 20";
                    case "power":
                        return "M11 1 L11 11 M6 4 A9 9 0 1 0 16 4";
                    case "keyboard":
                        return "M1 5 L21 5 L21 18 L1 18 Z M4 9 L6 9 M9 9 L11 9 M14 9 L16 9 M4 13 L6 13 M9 13 L18 13";
                    case "close":
                        return "M5 5 L17 17 M17 5 L5 17";
                    case "controls":
                        return "M2 6 L7 6 M11 6 L20 6 M7 3 L11 3 L11 9 L7 9 Z M2 16 L13 16 M17 16 L20 16 M13 13 L17 13 L17 19 L13 19 Z";
                    case "terminal":
                        return "M3 5 L8 10 L3 15 M11 16 L19 16";
                    case "files":
                        return "M2 6 L9 6 L11 9 L20 9 L20 19 L2 19 Z M2 6 L2 4 L9 4 L11 6 L20 6 L20 9";
                    case "wx-clear":
                        return "M15 11 A4 4 0 1 0 7 11 A4 4 0 1 0 15 11 M11 1 L11 4 M11 18 L11 21 M1 11 L4 11 M18 11 L21 11 M4 4 L6 6 M16 16 L18 18 M18 4 L16 6 M6 16 L4 18";
                    case "wx-partly":
                        return "M9 7 A3 3 0 1 0 3 7 M6 1 L6 2 M1 7 L2 7 M2 3 L3 4 M10 3 L9 4 M6 18 L18 18 A4 4 0 0 0 18 10 A6 6 0 0 0 7 11 A4 4 0 0 0 6 18";
                    case "wx-cloudy":
                        return "M5 18 L17 18 A4 4 0 0 0 17 10 A6 6 0 0 0 6 11 A4 4 0 0 0 5 18";
                    case "wx-fog":
                        return "M3 9 L19 9 M1 13 L21 13 M3 17 L19 17";
                    case "wx-drizzle":
                        return "M5 13 L17 13 A4 4 0 0 0 17 5 A6 6 0 0 0 6 6 A4 4 0 0 0 5 13 M7 16 L7 17 M11 18 L11 19 M15 16 L15 17";
                    case "wx-rain":
                        return "M5 12 L17 12 A4 4 0 0 0 17 4 A6 6 0 0 0 6 5 A4 4 0 0 0 5 12 M7 15 L5 20 M11 15 L9 20 M15 15 L13 20";
                    case "wx-snow":
                        return "M5 11 L17 11 A4 4 0 0 0 17 3 A6 6 0 0 0 6 4 A4 4 0 0 0 5 11 M7 15 L7 19 M5 17 L9 17 M15 15 L15 19 M13 17 L17 17 M11 18 L11 21";
                    case "wx-storm":
                        return "M5 11 L17 11 A4 4 0 0 0 17 3 A6 6 0 0 0 6 4 A4 4 0 0 0 5 11 M12 12 L9 17 L13 17 L10 22";
                    case "phone":
                        return "M5 2 L9 2 L10 7 L7 9 L13 15 L15 12 L20 13 L20 18 L17 20 L13 20 L2 9 L2 5 Z";
                    case "messages":
                        return "M2 3 L20 3 L20 15 L9 15 L4 19 L4 15 L2 15 Z M6 7 L16 7 M6 11 L13 11";
                    case "notes":
                        return "M4 2 L18 2 L18 20 L4 20 Z M7 6 L15 6 M7 10 L15 10 M7 14 L12 14";
                    case "settings":
                        return "M8 2 L14 2 L14 5 L17 7 L20 6 L22 11 L19 13 L19 16 L16 19 L13 18 L10 21 L6 19 L6 16 L3 14 L2 9 L5 7 L5 4 Z M8 11 A4 4 0 1 0 16 11 A4 4 0 1 0 8 11";
                    case "tasks":
                        return "M2 6 L16 6 L16 20 L2 20 Z M6 2 L20 2 L20 16";
                    case "system":
                        return "M7 5 L17 5 L17 17 L5 17 L5 5 Z M9 8 L14 8 L14 14 L8 14 L8 8 M1 8 L5 8 M1 13 L5 13 M17 8 L21 8 M17 13 L21 13 M8 1 L8 5 M13 1 L13 5 M8 17 L8 21 M13 17 L13 21";
                    case "home":
                        return "M2 10 L11 2 L20 10 M5 8 L5 20 L10 20 L10 14 L14 14 L14 20 L18 20 L18 8";
                    case "search":
                        return "M16 9 A6 6 0 1 0 4 9 A6 6 0 1 0 16 9 M14 14 L20 20";
                    case "back":
                        return "M14 4 L6 11 L14 18 M6 11 L21 11";
                    case "bell":
                        return "M4 16 L6 13 L6 8 A5 5 0 0 1 16 8 L16 13 L18 16 Z M9 19 L13 19";
                    case "clock":
                        return "M11 2 A9 9 0 1 1 10.99 2 Z M11 6 L11 11 L15 13 M4 1 L1 4 M18 1 L21 4";
                    case "night":
                        return "M11 2 L11 6 M11 16 L11 20 M2 11 L6 11 M16 11 L20 11 M7 7 L15 7 L15 15 L7 15 Z M10 10 L12 10 L12 12 L10 12 Z";
                    case "airplane":
                        return "M11 1 L13 4 L13 8 L21 13 L21 15 L13 12 L13 17 L16 19 L16 21 L11 19.5 L6 21 L6 19 L9 17 L9 12 L1 15 L1 13 L9 8 L9 4 Z";
                    case "moon":
                        return "M14 2 A9 9 0 1 0 20 15 A7 7 0 0 1 14 2 Z";
                    case "lock":
                        return "M4 10 L18 10 L18 20 L4 20 Z M7 10 L7 6 A4 4 0 0 1 15 6 L15 10 M11 14 L11 16";
                    case "capture":
                        return "M1 6 L1 1 L6 1 M16 1 L21 1 L21 6 M21 16 L21 21 L16 21 M6 21 L1 21 L1 16 M8 8 L14 8 L14 14 L8 14 Z";
                    case "edit":
                        return "M3 19 L4 14 L15 3 L19 7 L8 18 Z M13 5 L17 9";
                    case "play":
                        return "M6 3 L18 11 L6 19 Z";
                    case "pause":
                        return "M5 3 L9 3 L9 19 L5 19 Z M13 3 L17 3 L17 19 L13 19 Z";
                    case "next":
                        return "M3 4 L13 11 L3 18 Z M17 4 L17 18";
                    case "previous":
                        return "M19 4 L9 11 L19 18 Z M5 4 L5 18";
                    case "expand":
                        return "M4 7 L11 14 L18 7";
                    case "collapse":
                        return "M4 14 L11 7 L18 14";
                    case "check":
                        return "M3 11 L9 17 L20 5";
                    case "fingerprint":
                        return "M5 8 A7 8 0 0 1 17 8 M3 13 A9 9 0 0 1 4 7 M19 7 A9 9 0 0 1 19 15 M8 19 A9 10 0 0 1 7 11 A4 4 0 0 1 15 11 L15 13 M11 11 L11 15 A4 4 0 0 0 14 19 M18 18 A8 8 0 0 1 16 20";
                    case "torch":
                        return "M6 1 L16 1 L16 6 L13 10 L13 21 L9 21 L9 10 L6 6 Z M6 6 L16 6 M11 13 L11 16";
                    case "rotate":
                        return "M4 11 A7 7 0 0 1 17 6 M17 2 L17 6 L13 6 M18 11 A7 7 0 0 1 5 16 M5 20 L5 16 L9 16";
                    case "hotspot":
                        return "M11 13 L11 21 M8 21 L14 21 M7 9 A5 5 0 0 1 15 9 M4 6 A9 9 0 0 1 18 6 M11 10 L11 11";
                    case "location":
                        return "M11 21 L5 12 A7 7 0 1 1 17 12 Z M14 8 A3 3 0 1 0 8 8 A3 3 0 1 0 14 8";
                    case "charge":
                        return "M13 1 L4 13 L11 13 L9 21 L18 9 L11 9 Z";
                    case "saver":
                        return "M3 6 L17 6 L17 18 L3 18 Z M17 10 L20 10 L20 14 L17 14 M10 8 L7 12 L11 12 L8 16";
                    case "record":
                        return "M17 11 A6 6 0 1 0 5 11 A6 6 0 1 0 17 11 M13 11 A2 2 0 1 0 9 11 A2 2 0 1 0 13 11";
                    case "updates":
                        return "M11 2 L11 14 M6 9 L11 14 L16 9 M3 17 L3 20 L19 20 L19 17";
                    case "backup":
                        return "M3 4 L19 4 L19 20 L3 20 Z M7 4 L7 9 L15 9 L15 4 M7 14 L15 14 M7 17 L12 17";
                    case "access":
                        return "M13 3 A2 2 0 1 0 9 3 A2 2 0 1 0 13 3 M3 7 L19 7 M11 7 L11 13 M11 13 L7 21 M11 13 L15 21";
                    case "backlight":
                        return "M1 9 L21 9 L21 20 L1 20 Z M4 13 L6 13 M9 13 L13 13 M16 13 L18 13 M5 16 L17 16 M11 1 L11 5 M4 3 L6 6 M18 3 L16 6";
                    default:
                        return "M3 3 L19 3 L19 19 L3 19 Z M7 7 L10 7 M13 7 L16 7 M7 12 L10 12 M13 12 L16 12";
                    }
                }
            }
        }
    }
}
