import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// The choices for the spectrum: how it is drawn and in which colours. Used by the full-screen
// player's menu and by Settings; both change the same two settings.
ColumnLayout {
    id: root
    spacing: 10

    readonly property var styles: [
        {key: "bars", label: qsTr("Bars")},
        {key: "mirror", label: qsTr("Mirror")},
        {key: "segments", label: qsTr("Segments")},
        {key: "caps", label: qsTr("Caps")},
        {key: "wave", label: qsTr("Wave")},
        {key: "mountains", label: qsTr("Mountains")}
    ]
    readonly property var palettes: [
        {key: "mono", label: qsTr("Plain")},
        {key: "cover", label: qsTr("Cover")},
        {key: "aurora", label: qsTr("Aurora")},
        {key: "sunset", label: qsTr("Sunset")},
        {key: "ocean", label: qsTr("Ocean")},
        {key: "neon", label: qsTr("Neon")},
        {key: "fire", label: qsTr("Fire")},
        {key: "tokyo", label: qsTr("Tokyo")}
    ]

    Label {
        text: qsTr("Style")
        color: Theme.textMuted
        font.pixelSize: 12
        font.letterSpacing: 1.2
    }
    Flow {
        Layout.fillWidth: true
        spacing: 8
        Repeater {
            model: root.styles
            delegate: Rectangle {
                id: chip
                required property var modelData
                readonly property bool selected: AppSettings.visualizerStyle === modelData.key
                objectName: "visStyle_" + modelData.key
                implicitWidth: chipLabel.implicitWidth + 28
                implicitHeight: 34
                radius: 17
                color: selected ? Theme.primaryContainer : Theme.cardHigh
                border.color: selected ? Theme.primary : "transparent"
                Label {
                    id: chipLabel
                    anchors.centerIn: parent
                    text: chip.modelData.label
                    color: chip.selected ? Theme.text : Theme.textDim
                    font.pixelSize: 13
                }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: AppSettings.visualizerStyle = chip.modelData.key
                }
            }
        }
    }

    Label {
        text: qsTr("Colours")
        color: Theme.textMuted
        font.pixelSize: 12
        font.letterSpacing: 1.2
    }
    Flow {
        Layout.fillWidth: true
        spacing: 8
        Repeater {
            model: root.palettes
            delegate: Rectangle {
                id: pchip
                required property var modelData
                readonly property bool selected: AppSettings.visualizerPalette === modelData.key
                readonly property var swatch: AppSettings.visualizerSwatch(modelData.key)
                objectName: "visPalette_" + modelData.key
                implicitWidth: row.implicitWidth + 24
                implicitHeight: 34
                radius: 17
                color: selected ? Theme.primaryContainer : Theme.cardHigh
                border.color: selected ? Theme.primary : "transparent"
                Row {
                    id: row
                    anchors.centerIn: parent
                    spacing: 8
                    Rectangle {
                        width: 22
                        height: 12
                        radius: 6
                        anchors.verticalCenter: parent.verticalCenter
                        gradient: Gradient {
                            orientation: Gradient.Horizontal
                            GradientStop { position: 0.0; color: pchip.swatch[0] }
                            GradientStop { position: 0.5; color: pchip.swatch[1] }
                            GradientStop { position: 1.0; color: pchip.swatch[2] }
                        }
                    }
                    Label {
                        text: pchip.modelData.label
                        color: pchip.selected ? Theme.text : Theme.textDim
                        font.pixelSize: 13
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: AppSettings.visualizerPalette = pchip.modelData.key
                }
            }
        }
    }
}
