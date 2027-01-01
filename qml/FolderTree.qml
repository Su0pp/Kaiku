import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// The folders of the library as a tree, for the desktop's folder view: the library folder (or folders) at the
// top, each opening into the folders inside it. Choosing one tells the page, which lists its songs.
Rectangle {
    id: root

    // the folder that is chosen (a path)
    property string selected: ""
    signal chosen(string path)

    radius: Theme.radiusL
    color: Theme.surface
    border.color: Theme.outline
    border.width: 1

    // the folders that are open: path -> true
    property var open: ({})
    // what the list shows, top to bottom: {name, path, count, depth, hasChildren, open}
    property var rows: []
    readonly property alias view: view

    function entriesOf(path) { return Library.folderEntries(path) }

    function rebuild() {
        const out = []
        const add = (entries, depth) => {
            for (const e of entries) {
                const kids = root.entriesOf(e.path)
                const isOpen = kids.length > 0 && root.open[e.path] === true
                out.push({name: e.name, path: e.path, count: e.count, depth: depth, hasChildren: kids.length > 0, open: isOpen})
                if (isOpen)
                    add(kids, depth + 1)
            }
        }
        add(root.entriesOf(""), 0)
        root.rows = out
    }
    function toggle(path) {
        const o = Object.assign({}, root.open)
        o[path] = !o[path]
        root.open = o
        rebuild()
    }
    // open every folder from the library folder down to `path`, so that it is in the list
    function reveal(path) {
        const o = Object.assign({}, root.open)
        for (const c of Library.folderCrumbs(path))
            if (c.path !== path)
                o[c.path] = true
        root.open = o
        rebuild()
    }

    Component.onCompleted: {
        // a single library folder starts open, like the top of a file manager
        const tops = root.entriesOf("")
        if (tops.length === 1)
            root.open = ({[tops[0].path]: true})
        rebuild()
    }
    Connections {
        target: Library
        function onScanFinished() { root.rebuild() }
        function onFoldersChanged() { root.rebuild() }
    }

    ListView {
        id: view
        objectName: "folderTreeList"
        anchors.fill: parent
        anchors.margins: 8
        clip: true
        model: root.rows
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { }

        delegate: Rectangle {
            id: row
            required property var modelData
            readonly property bool current: root.selected === modelData.path
            objectName: "treeRow"
            property string path: modelData.path
            property string name: modelData.name
            property int count: modelData.count
            width: view.width
            height: 40
            radius: 12
            color: current ? Theme.primaryContainer : area.containsMouse ? Theme.card : "transparent"

            MouseArea {
                id: area
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.chosen(row.modelData.path)
                onDoubleClicked: if (row.modelData.hasChildren) root.toggle(row.modelData.path)
            }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 6 + row.modelData.depth * 18
                anchors.rightMargin: 12
                spacing: 6

                Item {
                    Layout.preferredWidth: 24
                    Layout.preferredHeight: 24
                    Icon {
                        objectName: "treeArrow"
                        visible: row.modelData.hasChildren
                        anchors.centerIn: parent
                        name: "chevronRight"
                        size: 20
                        color: Theme.textDim
                        rotation: row.modelData.open ? 90 : 0
                        Behavior on rotation { NumberAnimation { duration: 120 } }
                    }
                    MouseArea {
                        anchors.fill: parent
                        enabled: row.modelData.hasChildren
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.toggle(row.modelData.path)
                    }
                }
                Icon {
                    name: "folder"
                    size: 20
                    color: row.current ? Theme.text : Theme.primary
                }
                Label {
                    Layout.fillWidth: true
                    text: row.modelData.name
                    color: Theme.text
                    font.pixelSize: 14
                    font.weight: row.current ? Font.Medium : Font.Normal
                    elide: Text.ElideRight
                }
                Label {
                    text: row.modelData.count
                    color: Theme.textMuted
                    font.pixelSize: 12
                }
            }
        }
    }
}
