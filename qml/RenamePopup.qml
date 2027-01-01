import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// Names the files of some songs from a pattern, and moves them into folders to match.
//
//   renamePopup.openFor([trackId, ...])
//
// The list shows every file's old and new name before anything happens.
Popup {
    id: root

    property var app
    property var trackIds: []
    property var plan: []
    property string outcome            // what happened, after Rename
    readonly property int moves: countOf("move")
    readonly property int unchanged: countOf("same")
    readonly property int blocked: plan.length - moves - unchanged
    readonly property var presets: [
        {label: qsTr("Artist / Album / 01 - Title"), pattern: "%albumartist%/%album%/%track% - %title%"},
        {label: qsTr("Artist / Year - Album / 01 - Title"), pattern: "%albumartist%/%year% - %album%/%track% - %title%"},
        {label: qsTr("Artist / Album / 1-01 - Title"), pattern: "%albumartist%/%album%/%disc%-%track% - %title%"},
        {label: qsTr("Artist - Title"), pattern: "%artist% - %title%"}
    ]

    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    dim: true
    focus: true
    width: Math.min(900, parent.width - 48)
    height: Math.min(680, parent.height - 48)
    padding: 28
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

    function countOf(status) {
        let n = 0
        for (const r of plan)
            if (r.status === status)
                ++n
        return n
    }
    function openFor(ids) {
        trackIds = ids
        outcome = ""
        patternBox.text = Library.renamePattern()
        refresh()
        open()
        patternBox.forceActiveFocus()
    }
    function refresh() {
        plan = Library.renamePlan(trackIds, patternBox.text)
    }
    function apply() {
        const r = Library.renameApply(trackIds, patternBox.text)
        Library.setRenamePattern(patternBox.text)
        if (r.error) {
            outcome = r.error
            return
        }
        if (r.failed.length > 0) {
            outcome = qsTr("%1 moved, %2 failed: %3").arg(r.moved).arg(r.failed.length).arg(r.failed[0].error)
            refresh()
            return
        }
        close()
    }

    contentItem: ColumnLayout {
        spacing: 14

        Label {
            Layout.fillWidth: true
            text: qsTr("Rename and move files")
            color: Theme.text
            font.pixelSize: 22
            font.weight: Font.Medium
        }
        Label {
            Layout.fillWidth: true
            text: qsTr("Names and folders are made from the tags, inside each song's library folder. Parts you can use: %artist%, %albumartist%, %album%, %title%, %track%, %disc%, %year%, %genre%. Use / to start a folder.")
            color: Theme.textMuted
            font.pixelSize: 13
            wrapMode: Text.Wrap
        }

        TextField {
            id: patternBox
            objectName: "rnPattern"
            Layout.fillWidth: true
            implicitHeight: 44
            color: Theme.text
            font.pixelSize: 15
            font.family: "monospace"
            selectByMouse: true
            leftPadding: 18
            rightPadding: 18
            background: Rectangle {
                radius: 22
                color: Theme.surface
                border.width: 2
                border.color: patternBox.activeFocus ? Theme.primary : "transparent"
            }
            onTextChanged: root.refresh()
        }

        Flow {
            Layout.fillWidth: true
            spacing: 8
            Repeater {
                model: root.presets
                delegate: PillButton {
                    required property int index
                    required property var modelData
                    objectName: "rnPreset_" + index
                    filled: false
                    implicitHeight: 34
                    text: modelData.label
                    onClicked: patternBox.text = modelData.pattern
                }
            }
        }

        // old name -> new name
        ListView {
            id: preview
            objectName: "rnList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 2
            model: root.plan
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}

            delegate: Rectangle {
                id: rowItem
                required property var modelData
                objectName: "rnRow"
                property string status: modelData.status
                width: ListView.view.width - 12
                height: col.implicitHeight + 12
                radius: 10
                color: Theme.alpha(Theme.text, 0.04)

                ColumnLayout {
                    id: col
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.margins: 12
                    spacing: 1
                    Label {
                        Layout.fillWidth: true
                        text: rowItem.modelData.from || ""
                        color: Theme.textMuted
                        font.pixelSize: 12
                        elide: Text.ElideMiddle
                    }
                    Label {
                        Layout.fillWidth: true
                        text: rowItem.status === "move" ? "→ " + rowItem.modelData.to
                              : rowItem.status === "same" ? qsTr("Already named like this")
                              : "✕ " + (rowItem.modelData.reason || "")
                        color: rowItem.status === "move" ? Theme.text : rowItem.status === "same" ? Theme.textMuted : Theme.error
                        font.pixelSize: 13
                        elide: Text.ElideMiddle
                    }
                }
            }
        }

        Label {
            objectName: "rnStatus"
            Layout.fillWidth: true
            text: root.outcome.length > 0 ? root.outcome
                  : qsTr("%1 will be moved").arg(root.moves)
                    + (root.unchanged > 0 ? qsTr(", %1 already fine").arg(root.unchanged) : "")
                    + (root.blocked > 0 ? qsTr(", %1 cannot be renamed").arg(root.blocked) : "")
            color: root.outcome.length > 0 || root.blocked > 0 ? Theme.error : Theme.textDim
            font.pixelSize: 13
            wrapMode: Text.Wrap
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Item { Layout.fillWidth: true }
            PillButton {
                objectName: "rnCancel"
                text: qsTr("Cancel")
                filled: false
                onClicked: root.close()
            }
            PillButton {
                objectName: "rnApply"
                text: qsTr("Rename")
                enabled: root.moves > 0
                onClicked: root.apply()
            }
        }
    }
}
