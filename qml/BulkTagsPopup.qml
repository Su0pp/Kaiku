import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// Changes the tags of many songs at once, by a rule: find and replace in a field, number the songs in
// the order of the list, or tidy up (extra spaces, capital letters). The list shows what would change,
// for every song, before anything is written.
//
//   bulkTags.openFor([trackId, ...])     // in the order the songs are listed
Popup {
    id: root

    property var app
    property var trackIds: []
    property string mode: "replace"            // replace | number | tidy
    property string field: "artist"
    property var tidyFields: ["title", "artist", "album", "albumArtist", "genre"]
    property string caseMode: "none"
    property string problem

    readonly property var fieldChoices: [
        {key: "title", label: qsTr("Title")},
        {key: "artist", label: qsTr("Artist")},
        {key: "albumArtist", label: qsTr("Album artist")},
        {key: "album", label: qsTr("Album")},
        {key: "genre", label: qsTr("Genre")}
    ]
    readonly property var op: ({
        kind: mode,
        field: field,
        find: findBox.text,
        replace: withBox.text,
        matchCase: matchCase.checked,
        regex: regexSwitch.checked,
        start: Math.max(0, parseInt(startBox.text) || 0),
        fields: tidyFields,
        spaces: spacesSwitch.checked,
        "case": caseMode
    })
    // what would change (asked again whenever a setting changes)
    readonly property var plan: Library.bulkTagPlan(trackIds, op)
    readonly property var changes: plan.changes || []
    readonly property int songs: plan.songs || 0

    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    dim: true
    focus: true
    width: Math.min(820, parent.width - 48)
    height: Math.min(660, parent.height - 48)
    padding: 28
    closePolicy: Popup.CloseOnEscape

    function openFor(ids) {
        trackIds = ids
        problem = ""
        findBox.text = ""
        withBox.text = ""
        startBox.text = "1"
        open()
    }

    function labelOf(key) {
        for (const f of fieldChoices)
            if (f.key === key)
                return f.label
        return key === "trackNo" ? qsTr("Track") : key
    }

    function apply() {
        const r = Library.bulkTagApply(trackIds, op)
        if (r.error && r.error.length > 0) {
            problem = r.error
            return
        }
        const failed = r.failed || []
        if (r.written === 0 && failed.length > 0) {
            problem = qsTr("Could not save: %1 (%2)").arg(failed[0].path.split("/").pop()).arg(failed[0].error)
            return
        }
        close()
        if (failed.length > 0)
            app.dialog.info(qsTr("%1 files could not be saved").arg(failed.length),
                            failed[0].path.split("/").pop() + ": " + failed[0].error)
    }

    Overlay.modal: Rectangle {
        color: Theme.alpha("#000000", 0.55)
    }
    background: Rectangle {
        radius: Theme.radiusL
        color: Theme.card
        border.color: Theme.outline
        border.width: 1
    }

    // a small choice button
    component Chip: Rectangle {
        id: chip
        property string text
        property bool selected: false
        signal clicked
        implicitWidth: chipLabel.implicitWidth + 28
        implicitHeight: 34
        radius: 17
        color: selected ? Theme.primaryContainer : Theme.cardHigh
        border.color: selected ? Theme.primary : "transparent"
        Label {
            id: chipLabel
            anchors.centerIn: parent
            text: chip.text
            color: chip.selected ? Theme.text : Theme.textDim
            font.pixelSize: 13
        }
        MouseArea {
            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            onClicked: chip.clicked()
        }
    }
    // a text box of the same look as the tag editor's
    component Box: TextField {
        Layout.fillWidth: true
        implicitHeight: 42
        implicitWidth: 40
        clip: true
        placeholderTextColor: Theme.textMuted
        color: Theme.text
        font.pixelSize: 15
        selectByMouse: true
        leftPadding: 16
        rightPadding: 16
        background: Rectangle {
            radius: 14
            color: Theme.surface
            border.width: 2
            border.color: parent.activeFocus ? Theme.primary : "transparent"
        }
    }

    contentItem: ColumnLayout {
        spacing: 14

        Label {
            Layout.fillWidth: true
            text: qsTr("Change tags of %1 songs").arg(root.trackIds.length)
            color: Theme.text
            font.pixelSize: 22
            font.weight: Font.Medium
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Chip {
                objectName: "bulkMode_replace"
                text: qsTr("Find and replace")
                selected: root.mode === "replace"
                onClicked: root.mode = "replace"
            }
            Chip {
                objectName: "bulkMode_number"
                text: qsTr("Number songs")
                selected: root.mode === "number"
                onClicked: root.mode = "number"
            }
            Chip {
                objectName: "bulkMode_tidy"
                text: qsTr("Tidy up")
                selected: root.mode === "tidy"
                onClicked: root.mode = "tidy"
            }
            Item {
                Layout.fillWidth: true
            }
        }

        // the settings of the chosen kind of change (all three exist; only one is shown)
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 10
            visible: root.mode === "replace"

            RowLayout {
                spacing: 8
                Repeater {
                    model: root.fieldChoices
                    delegate: Chip {
                        required property var modelData
                        objectName: "bulkField_" + modelData.key
                        text: modelData.label
                        selected: root.field === modelData.key
                        onClicked: root.field = modelData.key
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Box {
                    id: findBox
                    objectName: "bulkFind"
                    placeholderText: qsTr("Find")
                }
                Label {
                    text: "→"
                    color: Theme.textMuted
                    font.pixelSize: 18
                }
                Box {
                    id: withBox
                    objectName: "bulkReplace"
                    placeholderText: qsTr("Replace with (empty: remove it)")
                }
            }
            RowLayout {
                spacing: 18
                RowLayout {
                    spacing: 8
                    ToggleSwitch {
                        id: matchCase
                        objectName: "bulkMatchCase"
                    }
                    Label {
                        text: qsTr("Match case")
                        color: Theme.textDim
                        font.pixelSize: 13
                    }
                }
                RowLayout {
                    spacing: 8
                    ToggleSwitch {
                        id: regexSwitch
                        objectName: "bulkRegex"
                    }
                    Label {
                        text: qsTr("Pattern (regular expression; \\1 \\2 … in the replacement are its groups)")
                        color: Theme.textDim
                        font.pixelSize: 13
                    }
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 10
            visible: root.mode === "number"

            Label {
                Layout.fillWidth: true
                text: qsTr("Gives the songs the track numbers 1, 2, 3 … in the order of the list you came from. Every album starts again at the first number.")
                color: Theme.textDim
                font.pixelSize: 13
                wrapMode: Text.WordWrap
            }
            RowLayout {
                spacing: 10
                Label {
                    text: qsTr("Start at")
                    color: Theme.textDim
                    font.pixelSize: 13
                }
                Box {
                    id: startBox
                    objectName: "bulkStart"
                    Layout.fillWidth: false
                    Layout.preferredWidth: 90
                    text: "1"
                    inputMethodHints: Qt.ImhDigitsOnly
                    validator: IntValidator { bottom: 0; top: 999 }
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 10
            visible: root.mode === "tidy"

            RowLayout {
                spacing: 8
                Repeater {
                    model: root.fieldChoices
                    delegate: Chip {
                        required property var modelData
                        objectName: "bulkTidyField_" + modelData.key
                        text: modelData.label
                        selected: root.tidyFields.indexOf(modelData.key) >= 0
                        onClicked: {
                            const list = root.tidyFields.slice()
                            const i = list.indexOf(modelData.key)
                            if (i >= 0)
                                list.splice(i, 1)
                            else
                                list.push(modelData.key)
                            root.tidyFields = list
                        }
                    }
                }
            }
            RowLayout {
                spacing: 8
                ToggleSwitch {
                    id: spacesSwitch
                    objectName: "bulkSpaces"
                    checked: true
                }
                Label {
                    text: qsTr("Remove extra spaces")
                    color: Theme.textDim
                    font.pixelSize: 13
                }
            }
            RowLayout {
                spacing: 8
                Label {
                    text: qsTr("Letters")
                    color: Theme.textDim
                    font.pixelSize: 13
                }
                Repeater {
                    model: [{key: "none", label: qsTr("Keep")}, {key: "title", label: qsTr("Title Case")},
                            {key: "upper", label: qsTr("UPPER CASE")}, {key: "lower", label: qsTr("lower case")}]
                    delegate: Chip {
                        required property var modelData
                        objectName: "bulkCase_" + modelData.key
                        text: modelData.label
                        selected: root.caseMode === modelData.key
                        onClicked: root.caseMode = modelData.key
                    }
                }
            }
        }

        // what would change
        Label {
            objectName: "bulkSummary"
            Layout.fillWidth: true
            text: root.plan.error && root.plan.error.length > 0 ? root.plan.error
                  : root.songs === 0 ? qsTr("Nothing would change.")
                  : qsTr("%1 of %2 songs would change:").arg(root.songs).arg(root.plan.selected || 0)
            color: root.plan.error && root.plan.error.length > 0 ? Theme.error : Theme.textDim
            font.pixelSize: 13
            wrapMode: Text.WordWrap
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: 0
            radius: 14
            color: Theme.surface
            clip: true

            ListView {
                id: list
                objectName: "bulkChanges"
                anchors.fill: parent
                anchors.margins: 6
                clip: true
                model: root.changes.length
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                WheelScroll { view: list }
                delegate: RowLayout {
                    id: line
                    required property int index
                    readonly property var change: root.changes[index] || ({})
                    width: ListView.view.width - 12
                    height: 30
                    spacing: 10
                    Label {
                        Layout.preferredWidth: parent.width * 0.3
                        text: line.change.name || ""
                        color: Theme.text
                        font.pixelSize: 13
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.preferredWidth: 90
                        text: root.labelOf(line.change.field || "")
                        color: Theme.textMuted
                        font.pixelSize: 12
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.fillWidth: true
                        text: (line.change.old || qsTr("(empty)")) + "  →  " + (line.change.new || qsTr("(empty)"))
                        color: Theme.textDim
                        font.pixelSize: 13
                        elide: Text.ElideRight
                    }
                }
            }
        }

        Label {
            Layout.fillWidth: true
            Layout.preferredHeight: 20
            text: root.problem.length > 0 ? root.problem : qsTr("This changes the tags in your files.")
            color: root.problem.length > 0 ? Theme.error : Theme.textMuted
            font.pixelSize: root.problem.length > 0 ? 13 : 12
            elide: Text.ElideRight
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Item {
                Layout.fillWidth: true
            }
            PillButton {
                objectName: "bulkCancel"
                text: qsTr("Cancel")
                filled: false
                onClicked: root.close()
            }
            PillButton {
                objectName: "bulkApply"
                text: root.songs > 0 ? qsTr("Change %1 songs").arg(root.songs) : qsTr("Change")
                enabled: root.songs > 0
                onClicked: root.apply()
            }
        }
    }
}
