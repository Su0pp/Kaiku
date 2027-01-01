import QtQuick
import QtQuick.Layouts

// All pages, and which of them is shown. Pages stay alive once they are built, so each keeps its scroll position.
StackLayout {
    id: root

    property var app
    readonly property alias songs: songsPage
    readonly property alias favorites: favoritesPage
    readonly property alias detail: detailPage

    // A page that is built when it is first shown, not at every start. It stays from then on, with its scroll position.
    component LazyPage: Loader {
        readonly property bool shown: StackLayout.isCurrentItem
        active: false
        onShownChanged: if (shown) active = true
        Component.onCompleted: if (shown) active = true
    }

    currentIndex: root.app.inDetail ? (root.app.route.type === "top" ? 7 : 4) : root.app.section === "favorites" ? 5 : root.app.section === "stats" ? 6 : root.app.section === "year" ? 13 : root.app.section === "home" ? 8 : root.app.section === "downloads" ? 9 : root.app.section === "settings" ? 10 : root.app.section === "health" ? 11 : root.app.section === "shortcuts" ? 12 : root.app.section === "match" ? 14 : root.app.section === "compare" ? 15 : root.app.section === "device" ? 16 : ["songs", "albums", "artists", "playlists"].indexOf(root.app.section)

    SongsPage {
        id: songsPage
        app: root.app
    }
    AlbumsPage {
        app: root.app
    }
    ArtistsPage {
        app: root.app
    }
    PlaylistsPage {
        app: root.app
    }
    DetailPage {
        id: detailPage
        app: root.app
        // the "View All" lists are pages of their own
        route: root.app.route.type === "top" ? ({type: "", key: ""}) : root.app.route
    }
    FavoritesPage {
        id: favoritesPage
        app: root.app
    }
    LazyPage {
        sourceComponent: StatsPage {
            objectName: "statsPage"
            app: root.app
        }
    }
    LazyPage {
        sourceComponent: TopListPage {
            objectName: "topListPage"
            app: root.app
            kind: root.app.route.type === "top" ? String(root.app.route.key) : "songs"
        }
    }
    HomePage {
        id: homePage
        objectName: "homePage"
        app: root.app
    }
    LazyPage {
        sourceComponent: DownloadsPage {
            objectName: "downloadsPage"
            app: root.app
        }
    }
    LazyPage {
        sourceComponent: SettingsPage {
            objectName: "settingsPage"
            app: root.app
        }
    }
    LazyPage {
        sourceComponent: HealthPage {
            objectName: "healthPage"
            app: root.app
        }
    }
    LazyPage {
        sourceComponent: ShortcutsPage {
            objectName: "shortcutsPage"
            app: root.app
        }
    }
    LazyPage {
        sourceComponent: YearPage {
            objectName: "yearPage"
            app: root.app
        }
    }
    LazyPage {
        sourceComponent: MatchPage {
            objectName: "matchPage"
            app: root.app
        }
    }
    LazyPage {
        sourceComponent: ComparePage {
            objectName: "comparePage"
            app: root.app
        }
    }
    LazyPage {
        sourceComponent: DevicePage {
            objectName: "devicePage"
            app: root.app
        }
    }
}
