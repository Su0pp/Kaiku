import QtQuick
import Kaiku.Native

// Everything that asks for a file or a folder: the music folders, playlists as files, the backup of your data, a picture
// for an artist.
Item {
    id: root

    property var app
    property var toast

    function chooseFolder() { folderDialog.open() }
    function chooseArtistPicture(name) {
        artistPictureDialog.artist = name
        artistPictureDialog.open()
    }

    // ---- playlists as files, and the backup of your data ---------------------------------------
    function importPlaylist() { m3uOpenDialog.open() }
    function exportPlaylist(id, name) {
        exportingId = id
        m3uSaveDialog.currentFile = Library.suggestedFile("music", name.replace(/[\\/:*?"<>|]/g, "_") + ".m3u8")
        m3uSaveDialog.open()
    }
    property real exportingId: 0
    function importPlaylistFile(path) {
        const r = Library.importPlaylist(path)
        if (!r.ok) {
            root.app.dialog.info(qsTr("Could not import"), r.error + (r.missing && r.missing.length ? "\n\n" + r.missing.slice(0, 8).join("\n") : ""))
            return
        }
        root.app.showPlaylist(r.playlistId)
        if (r.missing.length > 0)
            root.app.dialog.info(qsTr("Imported “%1”").arg(r.name),
                           qsTr("%1 songs added. %2 were not found in your library:").arg(r.added).arg(r.missing.length)
                           + "\n\n" + r.missing.slice(0, 8).join("\n") + (r.missing.length > 8 ? "\n…" : ""))
        else
            root.toast.show(qsTr("Imported “%1” with %2 songs").arg(r.name).arg(r.added), "", null)
    }
    function exportPlaylistFile(id, path) {
        const r = Library.exportPlaylist(id, path, false)
        if (r.ok)
            root.toast.show(qsTr("Saved “%1” with %2 songs").arg(r.name).arg(r.count), "", null)
        else
            root.app.dialog.info(qsTr("Could not export"), r.error)
    }
    function backupData() {
        backupSaveDialog.currentFile = Library.suggestedFile("documents", "kaiku-backup-" + Qt.formatDate(new Date(), "yyyy-MM-dd") + ".json")
        backupSaveDialog.open()
    }
    function backupFile(path) {
        const r = Library.backupWrite(path)
        if (r.ok)
            root.toast.show(qsTr("Backup saved: %1 playlists, %2 hearts, %3 plays").arg(r.playlists).arg(r.favorites).arg(r.plays), "", null)
        else
            root.app.dialog.info(qsTr("Could not back up"), r.error)
    }
    function restoreData() { backupOpenDialog.open() }
    function restoreFile(path) {
        const r = Library.backupInspect(path)
        if (!r.ok) {
            root.app.dialog.info(qsTr("Could not restore"), r.error)
            return
        }
        const parts = []
        if (r.playlists > 0) parts.push(qsTr("%1 playlists").arg(r.playlists))
        if (r.favorites > 0) parts.push(qsTr("%1 hearts").arg(r.favorites))
        if (r.instrumental > 0) parts.push(qsTr("%1 instrumental marks").arg(r.instrumental))
        if (r.plays > 0) parts.push(qsTr("%1 plays").arg(r.plays))
        if (r.smart > 0) parts.push(qsTr("%1 smart playlists").arg(r.smart))
        let note = r.unmatched > 0 ? "\n\n" + qsTr("%1 songs in the file are not in your library and are skipped.").arg(r.unmatched) : ""
        if (parts.length === 0) {
            root.app.dialog.info(qsTr("Nothing to restore"), qsTr("Everything in that backup is already here.") + note)
            return
        }
        root.app.dialog.confirm(qsTr("Restore this backup?"),
                          qsTr("This adds %1. Nothing you have now is removed or changed.").arg(parts.join(", ")) + note,
                          qsTr("Restore"), false, () => {
                              const d = Library.backupRestore(path)
                              root.toast.show(d.ok ? qsTr("Backup restored") : d.error, "", null)
                          })
    }

    FilePicker {
        id: folderDialog
        kind: "folder"
        title: qsTr("Add a music folder")
        onAccepted: Library.addFolder(selected)
    }
    FilePicker {
        id: m3uOpenDialog
        title: qsTr("Import a playlist")
        nameFilters: [qsTr("Playlists (*.m3u *.m3u8)"), qsTr("All files (*)")]
        onAccepted: root.importPlaylistFile(selected.toString())
    }
    FilePicker {
        id: m3uSaveDialog
        kind: "save"
        title: qsTr("Export playlist")
        defaultSuffix: "m3u8"
        nameFilters: [qsTr("Playlists (*.m3u8)")]
        onAccepted: root.exportPlaylistFile(root.exportingId, selected.toString())
    }
    FilePicker {
        id: artistPictureDialog
        property string artist
        title: qsTr("Choose a picture of %1").arg(artist)
        nameFilters: [qsTr("Images (*.jpg *.jpeg *.png *.webp *.bmp)")]
        onAccepted: {
            const why = ArtistPictures.choose(artist, selected.toString())
            if (why.length > 0) root.toast.showError(why, "", null)
        }
    }
    FilePicker {
        id: backupSaveDialog
        kind: "save"
        title: qsTr("Back up your data")
        defaultSuffix: "json"
        nameFilters: [qsTr("Kaiku backup (*.json)")]
        onAccepted: root.backupFile(selected.toString())
    }
    FilePicker {
        id: backupOpenDialog
        title: qsTr("Restore a backup")
        nameFilters: [qsTr("Kaiku backup (*.json)"), qsTr("All files (*)")]
        onAccepted: root.restoreFile(selected.toString())
    }
}
