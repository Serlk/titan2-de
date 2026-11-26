import QtQuick

// layer.effect for a transition: the item's own picture, corrupted (shaders/glitch.frag)
ShaderEffect {
    property color ink: Theme.accent
    property real amount: 0
    property real reveal: 1
    property real time: 0
    property vector2d resolution: Qt.vector2d(width, height)
    property real soft: 0
    fragmentShader: "qrc:/shaders/glitch.frag.qsb"
}
