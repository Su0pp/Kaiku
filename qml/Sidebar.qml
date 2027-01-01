import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

Rectangle {
    id: root

    signal navigate(string section)
    signal toggleCollapsed

    // The desktop sidebar can shrink to a column of icons: the logo is the button for it.
    property bool collapsible: false
    property bool collapsed: false

    property string section: "home"
    property string namePrefix: "nav_"   // the slide-out copy on a phone uses another one

    color: Theme.surface
    radius: Theme.radiusL
    clip: true

    readonly property string scanText: {
        if (Library.scanning)
            return Library.scanTotal > 0
                    ? qsTr("Scanning… %1 / %2").arg(Library.scanDone).arg(Library.scanTotal)
                    : qsTr("Looking for music…")
        return Library.lastScanSummary
    }

    // scrolls when the window is too low for every entry (a phone held sideways)
    Flickable {
        id: scroller
        objectName: root.namePrefix + "scroll"
        anchors.fill: parent
        contentWidth: width
        contentHeight: column.height + 40
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        flickableDirection: Flickable.VerticalFlick
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

    ColumnLayout {
        id: column
        x: root.collapsed ? 16 : 20
        y: 20
        width: scroller.width - 2 * x
        height: Math.max(implicitHeight, scroller.height - 40)
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            Layout.bottomMargin: 14
            spacing: 12

            AppLogo {
                objectName: root.namePrefix + "logo"
                size: 44

                HoverHandler {
                    enabled: root.collapsible
                    cursorShape: Qt.PointingHandCursor
                }
                MouseArea {
                    anchors.fill: parent
                    enabled: root.collapsible
                    onClicked: root.toggleCollapsed()
                }
                AppToolTip {
                    objectName: namePrefix + "logoTip"
                    visible: root.collapsible && logoHover.hovered
                    delay: 600
                    text: root.collapsed ? qsTr("Show the sidebar") : qsTr("Shrink the sidebar to icons")
                }
                HoverHandler { id: logoHover }
            }
            Label {
                visible: !root.collapsed
                text: "Kaiku"
                color: Theme.text
                font.pixelSize: 24
                font.weight: Font.Medium
            }
        }

        Column { // (not straight in the layout: rows that change while hidden can crash it, Qt 6.4)
            Layout.fillWidth: true
            visible: navRows.count > 0
            spacing: 6
            Repeater {
                id: navRows
                model: [
                    {id: "home", icon: "home", label: qsTr("Home"), count: 0},
                    {id: "songs", icon: "note", label: qsTr("Library"), count: Library.tracks.totalCount},
                    {id: "albums", icon: "album", label: qsTr("Albums"), count: Library.albums.totalCount},
                    {id: "artists", icon: "person", label: qsTr("Artists"), count: Library.artists.totalCount},
                    {id: "playlists", icon: "playlist", label: qsTr("Playlists"), count: Library.playlists.count},
                    {id: "favorites", icon: "heart", label: qsTr("Favorites"), count: Library.favorites.totalCount},
                    {id: "stats", icon: "chart", label: qsTr("Stats"), count: 0},
                    {id: "year", icon: "calendar", label: qsTr("Year in review"), count: 0},
                    {id: "downloads", icon: "download", label: qsTr("Downloads"), count: 0},
                    {id: "settings", icon: "settings", label: qsTr("Settings"), count: 0}
                ]

                delegate: Rectangle {
                    id: navItem
                    required property var modelData
                    readonly property bool selected: root.section === modelData.id

                    objectName: root.namePrefix + modelData.id
                    width: parent ? parent.width : 0
                    implicitHeight: 48
                    radius: root.collapsed ? 22 : 24
                    color: selected ? Theme.primaryContainer : navHover.hovered ? Theme.card : "transparent"

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: root.collapsed ? 0 : 18
                        anchors.rightMargin: root.collapsed ? 0 : 20
                        spacing: 12

                        Item { visible: root.collapsed; Layout.fillWidth: true }
                        Icon {
                            name: navItem.modelData.icon
                            color: navItem.selected ? Theme.text : Theme.textDim
                            size: 22
                        }
                        Item { visible: root.collapsed; Layout.fillWidth: true }
                        Label {
                            visible: !root.collapsed
                            Layout.fillWidth: true
                            text: navItem.modelData.label
                            color: navItem.selected ? Theme.text : Theme.textDim
                            font.pixelSize: 15
                            font.weight: navItem.selected ? Font.Medium : Font.Normal
                        }
                        Label {
                            visible: navItem.modelData.count > 0 && !root.collapsed
                            text: navItem.modelData.count
                            color: Theme.textMuted
                            font.pixelSize: 13
                        }
                    }
                    HoverHandler {
                        id: navHover
                        cursorShape: Qt.PointingHandCursor
                    }
                    AppToolTip {
                        objectName: namePrefix + navItem.modelData.id + "Tip"
                        visible: root.collapsed && navHover.hovered
                        text: navItem.modelData.label
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: root.navigate(navItem.modelData.id)
                    }
                }
            }
        }

        Item {
            Layout.fillHeight: true
        }

        // a newer Kaiku: stays until it is opened or closed
        Rectangle {
            objectName: root.namePrefix + "update"
            visible: Updates.available
            Layout.fillWidth: true
            Layout.preferredHeight: 44
            radius: 14
            color: Theme.alpha(Theme.primary, updateArea.containsMouse ? 0.24 : 0.16)

            MouseArea {
                id: updateArea
                objectName: root.namePrefix + "updateArea"
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: Qt.openUrlExternally(Updates.page)
            }
            AppToolTip {
                visible: root.collapsed && updateArea.containsMouse
                text: Updates.message
            }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: root.collapsed ? 0 : 12
                anchors.rightMargin: root.collapsed ? 0 : 6
                spacing: 8
                Icon {
                    Layout.fillWidth: root.collapsed
                    Layout.alignment: Qt.AlignCenter
                    name: "download"
                    color: Theme.primary
                    size: 20
                }
                Label {
                    visible: !root.collapsed
                    Layout.fillWidth: true
                    text: Updates.message
                    color: Theme.text
                    font.pixelSize: 13
                    elide: Text.ElideRight
                }
                IconButton {
                    objectName: root.namePrefix + "updateClose"
                    visible: !root.collapsed
                    implicitWidth: 30
                    implicitHeight: 30
                    iconSize: 16
                    icon: "close"
                    onClicked: Updates.dismiss()
                }
            }
        }

        // scan status
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 8
            visible: Library.scanning || Library.lastScanSummary.length > 0

            Rectangle {
                Layout.fillWidth: true
                implicitHeight: 6
                radius: 3
                color: Theme.cardHigh
                visible: Library.scanning

                Rectangle {
                    height: parent.height
                    radius: 3
                    color: Theme.primary
                    width: Library.scanTotal > 0 ? parent.width * Library.scanDone / Library.scanTotal : parent.width * 0.15
                    Behavior on width {
                        NumberAnimation { duration: 150 }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 4

                Label {
                    visible: !root.collapsed
                    Layout.fillWidth: true
                    text: root.scanText
                    color: Theme.textMuted
                    font.pixelSize: 12
                    elide: Text.ElideRight
                }
                IconButton {
                    implicitWidth: 34
                    implicitHeight: 34
                    icon: Library.scanning ? "close" : "refresh"
                    iconSize: 18
                    onClicked: Library.scanning ? Library.cancelScan() : Library.rescan()
                }
            }
        }
    }
    }
}
