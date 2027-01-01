import QtQuick

// Every window that opens over the pages: menus, dialogs, editors. Main.qml has a function for each (app.editTags(ids) ...).
Item {
    id: root

    property var app
    signal artistPictureRequested(string name) // a file is to be chosen for it

    readonly property alias dialog: appDialog
    readonly property alias trackMenu: trackMenuItem
    readonly property alias picker: playlistPicker
    readonly property alias smartEditor: smartEditor
    readonly property alias downloadOptions: downloadOptions
    readonly property alias tagEditor: tagEditor
    readonly property alias bulkTagsPopup: bulkTagsPopup
    readonly property alias artistPicturePopup: artistPicturePopup
    readonly property alias sharePopup: sharePopup
    readonly property alias sendPopup: sendPopup
    readonly property alias matchPopup: matchPopup
    readonly property alias convertPopup: convertPopup
    readonly property alias renamePopup: renamePopup
    readonly property alias mini: mini
    readonly property alias speedPopup: speedPopup
    readonly property alias outputPopup: outputPopup
    readonly property alias equalizerPopup: equalizerPopup
    readonly property alias romanEditor: romanEditor
    readonly property alias lyricsEditor: lyricsEditor
    readonly property alias duplicatesPopup: duplicatesPopup
    readonly property alias globalSearch: globalSearch

    // A window that is built when it is first needed, not at every start: lazy.get().open()
    component Lazy: Loader {
        active: false
        function get() {
            active = true
            return item
        }
    }

    AppDialog {
        id: appDialog
        objectName: "appDialog"
    }
    TrackMenu {
        id: trackMenuItem
        app: root.app
    }
    PlaylistPicker {
        id: playlistPicker
        app: root.app
    }
    Lazy {
        id: smartEditor
        sourceComponent: SmartEditor {
            objectName: "smartEditor"
            app: root.app
        }
    }
    Lazy {
        id: downloadOptions
        sourceComponent: DownloadOptions {
            objectName: "downloadOptions"
        }
    }
    Lazy {
        id: tagEditor
        sourceComponent: TagEditor {
            app: root.app
        }
    }
    Lazy {
        id: bulkTagsPopup
        sourceComponent: BulkTagsPopup {
            objectName: "bulkTagsPopup"
            app: root.app
        }
    }
    Lazy {
        id: artistPicturePopup
        sourceComponent: ArtistPicturePopup {
            objectName: "artistPicturePopup"
            app: root.app
            onChooseRequested: name => root.artistPictureRequested(name)
        }
    }
    Lazy {
        id: sharePopup
        sourceComponent: SharePopup {
            objectName: "sharePopup"
            app: root.app
        }
    }
    Lazy {
        id: sendPopup
        sourceComponent: SendPopup {
            objectName: "sendPopup"
            app: root.app
        }
    }
    Lazy {
        id: matchPopup
        sourceComponent: MatchPopup {
            objectName: "matchPopup"
            app: root.app
        }
    }
    Lazy {
        id: convertPopup
        sourceComponent: ConvertPopup {
            objectName: "convertPopup"
            app: root.app
        }
    }
    Lazy {
        id: renamePopup
        sourceComponent: RenamePopup {
            objectName: "renamePopup"
            app: root.app
        }
    }
    Lazy {
        id: mini
        sourceComponent: MiniPlayer {
            objectName: "miniPlayer"
            visible: false
            onExpandRequested: root.app.miniOpen = false
        }
    }
    Lazy {
        id: speedPopup
        sourceComponent: SpeedPopup {
            objectName: "speedPopup"
        }
    }
    Lazy {
        id: outputPopup
        sourceComponent: OutputPopup {
            objectName: "outputPopup"
        }
    }
    Lazy {
        id: equalizerPopup
        sourceComponent: EqualizerPopup {
            objectName: "equalizerPopup"
        }
    }
    Lazy {
        id: romanEditor
        sourceComponent: RomanEditor {
            objectName: "romanEditor"
            app: root.app
        }
    }
    Lazy {
        id: lyricsEditor
        sourceComponent: LyricsEditor {
            objectName: "lyricsEditor"
            app: root.app
        }
    }
    Lazy {
        id: duplicatesPopup
        sourceComponent: DuplicatesPopup {
            objectName: "duplicatesPopup"
            app: root.app
        }
    }
    Lazy {
        id: globalSearch
        sourceComponent: GlobalSearch {
            objectName: "globalSearch"
            app: root.app
        }
    }
}
