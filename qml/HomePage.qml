import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Shapes
import Kaiku.Native

// The start page: one album to show off, what you listened to lately, and what
// was added to the library most recently.
Item {
    id: root

    property var app
    property var featured: ({})
    property var continueItems: []
    property var forgottenItems: []
    property var addedItems: []
    readonly property alias flick: flick
    readonly property bool hasFeatured: featured.key !== undefined
    readonly property bool isEmpty: !hasFeatured && continueItems.length === 0 && addedItems.length === 0
    // bound to the revision so the heart follows every change
    readonly property bool featuredFavorite: { Library.favoritesRevision; return hasFeatured && Library.isAlbumFavorite(featured.key) }

    function refresh() {
        featured = Library.featuredAlbum()
        continueItems = Library.continueListening(20)
        forgottenItems = Library.forgottenFavorites(20)
        addedItems = Library.recentlyAddedAlbums(20)
    }
    Connections {
        target: Library
        function onStatsChanged() { if (root.visible) root.refresh() }
    }
    onVisibleChanged: if (visible) refresh()
    Component.onCompleted: refresh()

    Flickable {
        id: flick
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: column.implicitHeight + (root.app ? root.app.barSpace : 12)
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        WheelScroll { view: flick }

        ColumnLayout {
            id: column
            x: 0
            width: flick.width - 12
            spacing: 12
            visible: !root.isEmpty

            // ---- the featured album -------------------------------------------
            Item {
                id: hero
                objectName: "homeHero"
                visible: root.hasFeatured
                Layout.fillWidth: true
                Layout.preferredHeight: 268

                readonly property real corner: Theme.radiusL

                Rectangle {
                    anchors.fill: parent
                    color: Theme.card
                }
                // the cover's own colours, blurred, over the whole width ...
                readonly property string cover: root.hasFeatured ? "image://cover/" + root.featured.coverTrackId + "?sq=1&v=" + Library.coverVersion(root.featured.coverTrackId) : ""
                Image {
                    objectName: "homeHeroBackdrop"
                    anchors.fill: parent
                    source: hero.cover.length > 0 ? hero.cover + "&blur=1" : ""
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                    smooth: true
                }
                Rectangle {
                    anchors.fill: parent
                    gradient: Gradient {
                        orientation: Gradient.Horizontal
                        GradientStop { position: 0.0; color: Theme.alpha(Theme.bg, 0.82) }
                        GradientStop { position: 1.0; color: Theme.alpha(Theme.bg, 0.3) }
                    }
                }
                // ... and the whole cover, sharp, at the right, melting into them
                Image {
                    objectName: "homeHeroCover"
                    anchors.right: parent.right
                    height: parent.height
                    width: height
                    source: hero.cover.length > 0 ? hero.cover + (hero.width < 700 ? "&fade=0.6" : "&fade=0.35") : ""
                    sourceSize: Qt.size(600, 600)
                    asynchronous: true
                }
                // narrow (a phone): the text runs over the cover, which needs to be darker there
                Rectangle {
                    anchors.fill: parent
                    visible: hero.width < 700
                    gradient: Gradient {
                        orientation: Gradient.Horizontal
                        GradientStop { position: 0.0; color: Theme.alpha(Theme.bg, 0.55) }
                        GradientStop { position: 0.55; color: Theme.alpha(Theme.bg, 0.5) }
                        GradientStop { position: 1.0; color: Theme.alpha(Theme.bg, 0.1) }
                    }
                }
                // rounded corners: paint the page colour over everything outside the rounded rectangle
                Shape {
                    anchors.fill: parent
                    layer.enabled: true
                    layer.samples: 4
                    ShapePath {
                        strokeWidth: -1
                        fillColor: Theme.bg
                        fillRule: ShapePath.OddEvenFill
                        PathSvg {
                            path: {
                                const w = hero.width, h = hero.height, r = hero.corner
                                return "M0,0 H" + w + " V" + h + " H0 Z "
                                     + "M" + r + ",0 H" + (w - r) + " A" + r + "," + r + " 0 0 1 " + w + "," + r
                                     + " V" + (h - r) + " A" + r + "," + r + " 0 0 1 " + (w - r) + "," + h
                                     + " H" + r + " A" + r + "," + r + " 0 0 1 0," + (h - r)
                                     + " V" + r + " A" + r + "," + r + " 0 0 1 " + r + ",0 Z"
                            }
                        }
                    }
                }

                ColumnLayout {
                    anchors {
                        left: parent.left
                        leftMargin: 44
                        verticalCenter: parent.verticalCenter
                    }
                    width: Math.min(parent.width * 0.55, 560)
                    spacing: 6

                    Row {
                        spacing: 6
                        Icon {
                            anchors.verticalCenter: parent.verticalCenter
                            name: "album"
                            size: 14
                            color: Theme.primary
                        }
                        Label {
                            text: qsTr("Featured album")
                            color: Theme.primary
                            font.pixelSize: 12
                            font.weight: Font.Medium
                        }
                    }
                    Label {
                        objectName: "homeHeroTitle"
                        Layout.fillWidth: true
                        text: root.featured.title || ""
                        color: Theme.text
                        font.pixelSize: 42
                        font.weight: Font.Bold
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("By %1").arg(root.featured.artist || "")
                        color: Theme.textDim
                        font.pixelSize: 18
                        elide: Text.ElideRight
                    }
                    RowLayout {
                        Layout.topMargin: 14
                        spacing: 10

                        PillButton {
                            objectName: "homeHeroPlay"
                            icon: "play"
                            text: qsTr("Start listening")
                            onClicked: root.app.playAlbum(root.featured.key)
                        }
                        Rectangle {
                            implicitWidth: 44
                            implicitHeight: 44
                            radius: 22
                            color: Theme.alpha(Theme.bg, 0.5)
                            border.color: Theme.outline
                            IconButton {
                                objectName: "homeHeroHeart"
                                anchors.fill: parent
                                icon: root.featuredFavorite ? "heartFilled" : "heart"
                                iconColor: root.featuredFavorite ? Theme.primary : Theme.text
                                onClicked: Library.setAlbumFavorite(root.featured.key, !root.featuredFavorite)
                            }
                        }
                        Rectangle {
                            implicitWidth: 44
                            implicitHeight: 44
                            radius: 22
                            color: Theme.alpha(Theme.bg, 0.5)
                            border.color: Theme.outline
                            IconButton {
                                id: heroMore
                                objectName: "homeHeroMore"
                                anchors.fill: parent
                                icon: "more"
                                iconColor: Theme.text
                                onClicked: {
                                    // the album's songs are opened as the page's list, so the menu can act on them
                                    Library.openAlbum(root.featured.key)
                                    root.app.trackMenu.openFor({kind: "collection", model: Library.detail, title: root.featured.title || ""}, heroMore, width / 2, height)
                                }
                            }
                        }
                    }
                }
                // clicking elsewhere on the banner opens the album
                MouseArea {
                    anchors.fill: parent
                    z: -1
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.app.showAlbum(root.featured.key)
                }
            }

            // ---- rows -----------------------------------------------------------
            HomeRow {
                objectName: "continueRow"
                Layout.fillWidth: true
                title: qsTr("Continue listening")
                items: root.continueItems
                fallbackIcon: "note"
                onItemClicked: (item) => Player.playModel(Library.recent, item.index)
                onItemPlayClicked: (item) => Player.playModel(Library.recent, item.index)
            }
            HomeRow {
                objectName: "forgottenRow"
                Layout.fillWidth: true
                title: qsTr("Forgotten favorites")
                items: root.forgottenItems
                fallbackIcon: "note"
                // plays from the one clicked, on through the shelf
                onItemClicked: (item) => Player.playIds(root.forgottenItems.map(i => i.key), item.index)
                onItemPlayClicked: (item) => Player.playIds(root.forgottenItems.map(i => i.key), item.index)
            }
            HomeRow {
                objectName: "addedRow"
                Layout.fillWidth: true
                title: qsTr("Recently added")
                items: root.addedItems
                onItemClicked: (item) => root.app.showAlbum(item.key)
                onItemPlayClicked: (item) => root.app.playAlbum(item.key)
            }
        }
    }

    EmptyState {
        anchors.centerIn: parent
        visible: root.isEmpty
        icon: "home"
        title: qsTr("Nothing here yet")
        subtitle: qsTr("Add a music folder and your albums and listening history will show up here.")
    }
}
