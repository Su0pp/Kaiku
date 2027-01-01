import QtQuick
import Kaiku.Native

// What the keys do anywhere in the window (they can be changed on the Keyboard shortcuts page).
Item {
    id: root

    property var app
    property var search        // the page's filter field
    property bool typing: false // letters belong to a text field

    AppShortcut {
        action: "playPause"
        enabled: !root.typing
        onActivated: Player.toggle()
    }
    AppShortcut {
        action: "search"
        enabled: root.app.searchable
        onActivated: {
            root.search.forceActiveFocus()
            root.search.selectAll()
        }
    }
    AppShortcut {
        action: "undoClear"
        enabled: Player.canUndoClear
        onActivated: Player.undoClearQueue()
    }
    AppShortcut {
        action: "globalSearch"
        onActivated: root.app.openSearch()
    }
    AppShortcut {
        action: "queue"
        onActivated: root.app.queueOpen = !root.app.queueOpen
    }
    AppShortcut {
        action: "lyrics"
        onActivated: root.app.lyricsOpen = !root.app.lyricsOpen
    }
    AppShortcut {
        action: "miniPlayer"
        onActivated: root.app.toggleMini()
    }
    AppShortcut {
        action: "fullscreen"
        onActivated: root.app.fullOpen = !root.app.fullOpen
    }
    Shortcut {
        sequence: "Escape"
        enabled: root.app.fullOpen
        onActivated: root.app.fullOpen = false
    }
    AppShortcut {
        action: "back"
        enabled: root.app.inDetail
        onActivated: root.app.back()
    }
    AppShortcut {
        action: "next"
        onActivated: Player.next()
    }
    AppShortcut {
        action: "previous"
        onActivated: Player.previous()
    }
    AppShortcut {
        action: "volumeUp"
        onActivated: Player.volume = Math.min(1, Player.volume + 0.05)
    }
    AppShortcut {
        action: "volumeDown"
        onActivated: Player.volume = Math.max(0, Player.volume - 0.05)
    }
    AppShortcut {
        action: "speedUp"
        onActivated: Player.speed = Math.min(2, Player.speed + 0.05)
    }
    AppShortcut {
        action: "speedDown"
        onActivated: Player.speed = Math.max(0.5, Player.speed - 0.05)
    }
    AppShortcut {
        action: "speedReset"
        onActivated: Player.speed = 1
    }
    AppShortcut {
        action: "mute"
        onActivated: Player.toggleMute()
    }
    AppShortcut {
        action: "shortcuts"
        onActivated: root.app.goTo("shortcuts")
    }
}
