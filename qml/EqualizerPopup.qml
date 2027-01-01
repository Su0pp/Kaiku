import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// Ten-band equalizer with a preamp and presets (the ones that come with Kaiku and your own).
// Moving anything switches it on; it applies to everything that plays.
Popup {
    id: root

    property bool naming: false
    property string note

    readonly property var presetOptions: {
        const out = [{key: "", label: qsTr("Custom")}]
        for (const p of Equalizer.presets)
            out.push({key: p.name, label: p.name})
        return out
    }
    readonly property bool ownPreset: {
        for (const p of Equalizer.presets)
            if (p.name === Equalizer.preset)
                return !p.builtin
        return false
    }

    function openIt() {
        naming = false
        note = ""
        open()
    }
    function saveNamed() {
        if (Equalizer.savePreset(nameBox.text)) {
            naming = false
            note = ""
        } else {
            note = qsTr("Pick another name: it is empty, too long, or one of the built-in presets.")
        }
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    dim: true
    focus: true
    width: Math.min(760, parent.width - 48)
    height: Math.min(560, parent.height - 48)
    padding: Platform.isMobile ? 14 : 24
    closePolicy: Popup.CloseOnEscape

    Overlay.modal: Rectangle {
        color: Theme.alpha("#000000", 0.55)
    }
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
            spacing: 12
            Label {
                Layout.fillWidth: true
                text: qsTr("Equalizer")
                color: Theme.text
                font.pixelSize: 22
                font.weight: Font.Medium
            }
            Label {
                text: Equalizer.enabled ? qsTr("On") : qsTr("Off")
                color: Theme.textMuted
                font.pixelSize: 14
            }
            ToggleSwitch {
                objectName: "eqEnabled"
                checked: Equalizer.enabled
                onToggled: Equalizer.enabled = checked
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Picker {
                objectName: "eqPresetPicker"
                options: root.presetOptions
                current: Equalizer.preset
                onPicked: (key) => {
                    if (key !== "") {
                        Equalizer.applyPreset(key)
                        Equalizer.enabled = true
                    }
                }
            }
            PillButton {
                objectName: "eqSave"
                text: qsTr("Save as…")
                filled: false
                onClicked: {
                    root.naming = true
                    nameBox.text = ""
                    nameBox.forceActiveFocus()
                }
            }
            PillButton {
                objectName: "eqDelete"
                visible: root.ownPreset
                text: qsTr("Delete preset")
                filled: false
                onClicked: Equalizer.deletePreset(Equalizer.preset)
            }
            Item { Layout.fillWidth: true }
            PillButton {
                objectName: "eqReset"
                text: qsTr("Reset")
                filled: false
                onClicked: Equalizer.reset()
            }
        }

        RowLayout {
            Layout.fillWidth: true
            visible: root.naming
            spacing: 10
            TextField {
                id: nameBox
                objectName: "eqName"
                Layout.fillWidth: true
                placeholderText: qsTr("Name for this preset")
                color: Theme.text
                placeholderTextColor: Theme.textMuted
                selectByMouse: true
                onAccepted: root.saveNamed()
                background: Rectangle {
                    radius: 20
                    color: Theme.surface
                    border.width: 2
                    border.color: nameBox.activeFocus ? Theme.primary : "transparent"
                }
                leftPadding: 16
            }
            PillButton {
                objectName: "eqSaveOk"
                text: qsTr("Save")
                onClicked: root.saveNamed()
            }
            PillButton {
                text: qsTr("Cancel")
                filled: false
                onClicked: root.naming = false
            }
        }
        Label {
            Layout.fillWidth: true
            visible: root.note.length > 0
            text: root.note
            color: Theme.error
            font.pixelSize: 13
            wrapMode: Text.WordWrap
        }

        // the sliders: the preamp, a gap, then the ten bands
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 4
            opacity: Equalizer.enabled ? 1.0 : 0.55

            Repeater {
                model: 11
                delegate: ColumnLayout {
                    id: col
                    required property int index
                    readonly property bool isPre: index === 0
                    readonly property int band: index - 1
                    readonly property real db: isPre ? Equalizer.preamp : Equalizer.bands[band]
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.leftMargin: isPre ? 0 : (index === 1 ? (Platform.isMobile ? 6 : 18) : 0)
                    spacing: 6

                    Label {
                        Layout.alignment: Qt.AlignHCenter
                        text: (col.db > 0 ? "+" : "") + col.db.toFixed(1)
                        color: col.db === 0 ? Theme.textMuted : Theme.text
                        font.pixelSize: 12
                    }
                    Slider {
                        id: sl
                        objectName: col.isPre ? "eqPreamp" : "eqBand" + col.band
                        Layout.alignment: Qt.AlignHCenter
                        Layout.fillHeight: true
                        orientation: Qt.Vertical
                        from: -12
                        to: 12
                        stepSize: 0.5
                        snapMode: Slider.SnapAlways
                        Binding {
                            target: sl
                            property: "value"
                            value: col.db
                            when: !sl.pressed
                            restoreMode: Binding.RestoreNone
                        }
                        onMoved: {
                            if (col.isPre)
                                Equalizer.preamp = value
                            else
                                Equalizer.setBand(col.band, value)
                            Equalizer.enabled = true
                        }
                        implicitWidth: Platform.isMobile ? 24 : 36
                        background: Rectangle {
                            x: sl.leftPadding + sl.availableWidth / 2 - width / 2
                            y: sl.topPadding
                            width: 6
                            height: sl.availableHeight
                            radius: 3
                            color: Theme.cardHigh
                            Rectangle { // the 0 dB line
                                width: 14
                                height: 2
                                x: (parent.width - width) / 2
                                y: parent.height / 2 - 1
                                color: Theme.outline
                            }
                            Rectangle { // from 0 dB to the handle
                                width: parent.width
                                radius: 3
                                color: Theme.primary
                                y: Math.min(parent.height / 2, sl.handle.y + sl.handle.height / 2 - sl.topPadding)
                                height: Math.abs(sl.handle.y + sl.handle.height / 2 - sl.topPadding - parent.height / 2)
                            }
                        }
                        handle: Rectangle {
                            x: sl.leftPadding + sl.availableWidth / 2 - width / 2
                            y: sl.topPadding + sl.visualPosition * (sl.availableHeight - height)
                            width: 22
                            height: 8
                            radius: 4
                            color: Theme.primary
                        }
                    }
                    Label {
                        Layout.alignment: Qt.AlignHCenter
                        text: col.isPre ? qsTr("Pre") : Equalizer.labels[col.band]
                        color: Theme.textMuted
                        font.pixelSize: 12
                    }
                }
            }
        }

        Label {
            Layout.fillWidth: true
            text: qsTr("Boosts are balanced by lowering the volume a little, so loud songs do not distort. Hz; the last bands are kHz.")
            color: Theme.textMuted
            font.pixelSize: 12
            wrapMode: Text.WordWrap
        }
    }
}
