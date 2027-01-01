import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// Pick how the library is ordered: by what, and which way.
Popup {
    id: root

    property point anchorPoint
    readonly property bool plain: Library.sortKey === "default"

    parent: Overlay.overlay
    padding: 8
    width: 232
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    background: Rectangle {
        radius: 22
        color: Theme.card
        border.color: Theme.outline
        border.width: 1
    }

    function openAt(item) {
        const p = item.mapToItem(Overlay.overlay, item.width, item.height + 6)
        anchorPoint = p
        x = Math.max(8, Math.min(p.x - width, Overlay.overlay.width - width - 8))
        y = Math.max(8, Math.min(p.y, Overlay.overlay.height - implicitHeight - 8))
        open()
    }

    contentItem: ColumnLayout {
        spacing: 0

        Repeater {
            model: [
                {key: "default", label: qsTr("Default")},
                {key: "title", label: qsTr("Title")},
                {key: "artist", label: qsTr("Artist")},
                {key: "album", label: qsTr("Album")},
                {key: "duration", label: qsTr("Duration")},
                {key: "added", label: qsTr("Recently added")}
            ]
            delegate: MenuEntry {
                required property var modelData
                objectName: "sortOption_" + modelData.key
                Layout.fillWidth: true
                text: modelData.label
                checked: Library.sortKey === modelData.key
                onTriggered: {
                    // "recently added" means newest first; the other orders start from A to Z again
                    if (modelData.key === "added")
                        Library.sortDescending = true
                    else if (Library.sortKey === "added")
                        Library.sortDescending = false
                    Library.sortKey = modelData.key
                    root.close()
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.topMargin: 4
            Layout.bottomMargin: 4
            Layout.leftMargin: 8
            Layout.rightMargin: 8
            implicitHeight: 1
            color: Theme.outline
        }

        MenuEntry {
            objectName: "sortAscending"
            Layout.fillWidth: true
            icon: "arrowUp"
            text: qsTr("Ascending")
            enabled: !root.plain
            opacity: enabled ? 1 : 0.4
            checked: !root.plain && !Library.sortDescending
            onTriggered: {
                Library.sortDescending = false
                root.close()
            }
        }
        MenuEntry {
            objectName: "sortDescending"
            Layout.fillWidth: true
            icon: "arrowDown"
            text: qsTr("Descending")
            enabled: !root.plain
            opacity: enabled ? 1 : 0.4
            checked: !root.plain && Library.sortDescending
            onTriggered: {
                Library.sortDescending = true
                root.close()
            }
        }
    }
}
