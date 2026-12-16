import QtQuick
import QtQuick.Controls.Basic

// A responsive grid of cards. The delegate should be an AlbumCard whose
// `side` is bound to GridView.view.cellWidth.
GridView {
    id: grid

    property var app
    readonly property int columns: Math.max(2, Math.floor(width / 190))

    clip: true
    cellWidth: Math.floor(width / columns)
    cellHeight: cellWidth + 62
    boundsBehavior: Flickable.StopAtBounds
    reuseItems: true

    ScrollBar.vertical: ScrollBar {
        policy: ScrollBar.AsNeeded
    }
    WheelScroll {
        view: grid
    }
    footer: Item {
        width: grid.width
        height: grid.app ? grid.app.barSpace : 100
    }
}
