import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// The phone's bottom navigation: four places, the one you are in is lit. In landscape it is a rail down the
// left edge instead (`vertical`), where the height is what is scarce.
Rectangle {
    id: root

    property bool vertical: false
    // the parts of the screen the system covers (status bar, gesture bar, cut-out): the bar reaches under
    // them with its colour but keeps its tabs clear of them
    property real insetTop: 0
    property real insetBottom: 0
    property real insetLeft: 0

    property string section: "home"   // "" while a detail page is showing: Library stays lit then
    signal navigate(string section)

    implicitHeight: 56 + insetBottom
    implicitWidth: 80 + insetLeft
    color: Theme.surface

    // hairline along the edge towards the content: one for the bar, one for the rail
    Rectangle {
        visible: !root.vertical
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: 1
        color: Theme.outline
    }
    Rectangle {
        visible: root.vertical
        anchors { right: parent.right; top: parent.top; bottom: parent.bottom }
        width: 1
        color: Theme.outline
    }

    // sections that belong to a tab although the tab is not their own page
    function tabOf(s) {
        if (["songs", "albums", "artists", "favorites"].includes(s)) return "songs"
        if (s === "playlists") return "playlists"
        if (s === "device") return "home" // (its button is there)
        if (["settings", "stats", "year", "downloads", "health", "match", "compare", "shortcuts"].includes(s)) return "settings"
        return s
    }

    GridLayout {
        anchors {
            left: parent.left
            right: parent.right
            top: parent.top
            bottom: root.vertical ? undefined : parent.bottom
            leftMargin: root.vertical ? root.insetLeft : 0
            topMargin: root.vertical ? root.insetTop + 8 : 0
            bottomMargin: root.vertical ? 0 : root.insetBottom
        }
        flow: root.vertical ? GridLayout.TopToBottom : GridLayout.LeftToRight
        rows: root.vertical ? 4 : 1
        columns: root.vertical ? 1 : 4
        rowSpacing: 0
        columnSpacing: 0

        Repeater {
            model: [
                {id: "home", icon: "home", label: qsTr("Home")},
                {id: "songs", icon: "note", label: qsTr("Library")},
                {id: "playlists", icon: "playlist", label: qsTr("Playlists")},
                {id: "settings", icon: "settings", label: qsTr("Settings")}
            ]
            delegate: Item {
                id: tab
                required property var modelData
                readonly property bool selected: root.tabOf(root.section) === modelData.id
                objectName: "tab_" + modelData.id
                Layout.fillWidth: true
                Layout.fillHeight: !root.vertical
                Layout.preferredHeight: root.vertical ? 72 : -1

                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.top: parent.top
                    anchors.topMargin: 6
                    width: 64
                    height: 28
                    radius: 14
                    color: tab.selected ? Theme.primaryContainer : "transparent"
                    Icon {
                        anchors.centerIn: parent
                        name: tab.modelData.icon
                        size: 22
                        color: tab.selected ? Theme.text : Theme.textDim
                    }
                }
                Label {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 6
                    text: tab.modelData.label
                    color: tab.selected ? Theme.text : Theme.textDim
                    font.pixelSize: 12
                    font.weight: tab.selected ? Font.Medium : Font.Normal
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: root.navigate(tab.modelData.id)
                }
            }
        }
    }
}
