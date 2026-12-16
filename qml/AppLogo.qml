import QtQuick

// The app icon (data/icons/kaiku.svg): six rounded bars on Tokyo Night's dark square.
Item {
    id: root

    property real size: 44

    implicitWidth: size
    implicitHeight: size
    width: size
    height: size

    Rectangle {
        anchors.fill: parent
        radius: root.size * 112 / 512
        color: "#1a1b26"
    }
    // x, y, height in the icon's 512 square (28 wide, fully rounded)
    Repeater {
        model: [
            {x: 122, y: 216, h: 80, c: "#7dcfff"},
            {x: 170, y: 176, h: 160, c: "#7aa2f7"},
            {x: 218, y: 136, h: 240, c: "#bb9af7"},
            {x: 266, y: 186, h: 140, c: "#bb9af7"},
            {x: 314, y: 156, h: 200, c: "#7aa2f7"},
            {x: 362, y: 206, h: 100, c: "#7dcfff"}
        ]
        Rectangle {
            required property var modelData
            x: root.size * modelData.x / 512
            y: root.size * modelData.y / 512
            width: root.size * 28 / 512
            height: root.size * modelData.h / 512
            radius: width / 2
            color: modelData.c
        }
    }
}
