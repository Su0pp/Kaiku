import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// Playback speed, 0.5× to 2×. The pitch stays where it is, so a song only gets quicker or slower.
Popup {
    id: root

    readonly property var presets: [0.5, 0.75, 1, 1.25, 1.5, 2]

    function openIt() {
        open()
    }

    parent: Overlay.overlay
    x: Platform.isMobile ? (parent.width - width) / 2 : parent.width - width - 24
    y: parent.height - height - (Platform.isMobile ? 150 : 112)
    width: Math.min(360, parent.width - 32)
    padding: 20
    focus: true
    modal: false
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    background: Rectangle {
        radius: Theme.radiusL
        color: Theme.card
        border.color: Theme.outline
        border.width: 1
    }

    contentItem: ColumnLayout {
        spacing: 14

        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: qsTr("Playback speed")
                color: Theme.text
                font.pixelSize: 18
                font.weight: Font.Medium
            }
            Label {
                objectName: "speedValue"
                text: Theme.speedText(Player.speed)
                color: Player.speed === 1 ? Theme.textDim : Theme.primary
                font.pixelSize: 20
                font.weight: Font.Medium
            }
        }

        Slider {
            id: slider
            objectName: "speedSlider"
            Layout.fillWidth: true
            from: 0.5
            to: 2.0
            stepSize: 0.05
            snapMode: Slider.SnapAlways
            Binding {
                target: slider
                property: "value"
                value: Player.speed
                when: !slider.pressed
                restoreMode: Binding.RestoreNone
            }
            onMoved: Player.speed = value
            background: Rectangle {
                x: slider.leftPadding
                y: slider.topPadding + slider.availableHeight / 2 - height / 2
                width: slider.availableWidth
                height: 6
                radius: 3
                color: Theme.cardHigh
                Rectangle {
                    width: slider.visualPosition * parent.width
                    height: parent.height
                    radius: 3
                    color: Theme.primary
                }
                Rectangle { // the normal speed
                    x: parent.width * (1 - 0.5) / 1.5 - 1
                    y: -3
                    width: 2
                    height: 12
                    color: Theme.outline
                }
            }
            handle: Rectangle {
                x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
                y: slider.topPadding + slider.availableHeight / 2 - height / 2
                width: 20
                height: 20
                radius: 10
                color: Theme.primary
            }
        }

        Flow {
            Layout.fillWidth: true
            spacing: 8
            Repeater {
                model: root.presets
                delegate: Rectangle {
                    id: chip
                    required property real modelData
                    readonly property bool selected: Math.abs(Player.speed - modelData) < 0.001
                    objectName: "speed_" + Math.round(modelData * 100)
                    implicitWidth: chipLabel.implicitWidth + 26
                    implicitHeight: 34
                    radius: 17
                    color: selected ? Theme.primaryContainer : Theme.cardHigh
                    border.color: selected ? Theme.primary : "transparent"
                    Label {
                        id: chipLabel
                        anchors.centerIn: parent
                        text: Theme.speedText(chip.modelData)
                        color: chip.selected ? Theme.text : Theme.textDim
                        font.pixelSize: 13
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: Player.speed = chip.modelData
                    }
                }
            }
        }

        Label {
            Layout.fillWidth: true
            text: qsTr("The pitch stays the same. It is kept between sessions.")
            color: Theme.textMuted
            font.pixelSize: 12
            wrapMode: Text.WordWrap
        }
    }
}
