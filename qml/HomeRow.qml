import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// One titled row of cards on the Home page, with arrows to page through it.
// `items` is a list of {key, title, subtitle, coverTrackId} maps.
Item {
    id: root

    property string title
    property var items: []
    property bool showPlay: true
    property string fallbackIcon: "album"
    readonly property alias list: list
    signal itemClicked(var item)
    signal itemPlayClicked(var item)

    visible: items.length > 0
    implicitHeight: visible ? head.height + list.height + 8 : 0

    // one page = as many whole cards as fit
    function page(direction) {
        const card = 176
        const step = Math.max(1, Math.floor(list.width / card)) * card
        const max = Math.max(0, list.contentWidth - list.width)
        slide.stop()
        slide.from = list.contentX
        slide.to = Math.max(0, Math.min(max, list.contentX + direction * step))
        slide.start()
    }
    NumberAnimation {
        id: slide
        target: list
        property: "contentX"
        duration: Theme.scrollDuration + 120
        easing.type: Easing.OutCubic
    }

    RowLayout {
        id: head
        anchors {
            left: parent.left
            right: parent.right
            top: parent.top
        }
        height: 56

        Label {
            Layout.fillWidth: true
            text: root.title
            color: Theme.text
            font.pixelSize: 22
            font.weight: Font.DemiBold
        }
        IconButton {
            objectName: "rowPrev"
            implicitWidth: 36
            implicitHeight: 36
            icon: "chevronLeft"
            iconColor: enabled ? Theme.text : Theme.textMuted
            enabled: list.contentX > 1
            onClicked: root.page(-1)
        }
        IconButton {
            objectName: "rowNext"
            implicitWidth: 36
            implicitHeight: 36
            icon: "chevronRight"
            iconColor: enabled ? Theme.text : Theme.textMuted
            enabled: list.contentX < list.contentWidth - list.width - 1
            onClicked: root.page(1)
        }
    }

    ListView {
        id: list
        objectName: "homeList"
        anchors {
            left: parent.left
            right: parent.right
            top: head.bottom
            leftMargin: -10 // the cards have a 10 px inset of their own: line the covers up with the title
            rightMargin: -10
        }
        height: 176 + 62
        orientation: ListView.Horizontal
        clip: true
        model: root.items
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentWidth > width
        reuseItems: true

        delegate: AlbumCard {
            required property var modelData
            objectName: "homeCard"
            side: 176
            coverTrackId: modelData.coverTrackId
            title: modelData.title
            subtitle: modelData.subtitle
            fallbackIcon: root.fallbackIcon
            showPlay: root.showPlay
            onClicked: root.itemClicked(modelData)
            onPlayClicked: root.itemPlayClicked(modelData)
        }
    }
}
