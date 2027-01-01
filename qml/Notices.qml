import QtQuick
import Kaiku.Native

// What happens somewhere in Kaiku and is worth a message at the bottom of the window.
Item {
    id: root

    property var app
    property var toast
    property var popups // (messages show behind an open window, so those that are about it close it)

    Connections {
        target: Updates
        function onFound(name) {
            root.toast.show((Updates.message + " " + Updates.hint).trim(), qsTr("Show"), () => Qt.openUrlExternally(Updates.page), 15000)
        }
    }
    Connections {
        target: DeviceSync
        function onPaired(name) { root.toast.show(qsTr("Paired with %1").arg(name), "", null) }
        // syncs that start by themselves are quiet; Settings shows how they went
        function onSynced(name, summary, asked) { if (asked) root.toast.show(qsTr("Synced with %1").arg(name) + ". " + summary, "", null) }
        function onSyncFailed(name, message, asked) { if (asked) root.toast.showError(message, "", null) }
        function onTransferStarted(name, sending, songs) {
            if (!sending) root.toast.show(songs === 1 ? qsTr("Receiving a song from %1").arg(name) : qsTr("Receiving %1 songs from %2").arg(songs).arg(name), "", null)
        }
        function onTransferFinished(name, sending, ok, message) {
            if (root.popups.sendPopup.item) root.popups.sendPopup.item.close() // (messages show behind an open window)
            if (ok) root.toast.show((sending ? qsTr("Sent to %1").arg(name) : qsTr("Received from %1").arg(name)) + ": " + message, "", null)
            else root.toast.showError(message, "", null)
        }
    }
    Connections {
        target: DeviceRemote
        function onMoved(message) { root.toast.show(message, "", null) }
        function onFailed(message) { root.toast.showError(message, "", null) }
        function onPlayed(id, message) {
            if (root.app.section === "device") root.toast.show(message, "", null)
            else root.toast.show(message, qsTr("Controls"), () => root.app.openDevice(id))
        }
        function onNotThere(id, trackId, title) {
            const d = DeviceSync.devices.find(x => x.id === id)
            root.toast.showError(qsTr("“%1” is not on %2").arg(title).arg(d ? d.name : ""), qsTr("Send it"), () => root.app.sendMusic([trackId], title))
        }
        function onArrived(from, message) { root.toast.show(qsTr("Music from %1").arg(from) + message, "", null) }
    }
    Connections {
        target: Converter
        function onFinished(message, ok) {
            if (root.popups.convertPopup.item) root.popups.convertPopup.item.close()
            if (ok) root.toast.show(message, "", null)
            else root.toast.showError(message, "", null)
        }
    }
    // (the lyrics panel shows this itself; the phone has none)
    Connections {
        target: Lyrics
        enabled: root.app.compact
        function onPublishChanged() {
            if (Lyrics.publishState === "done") root.app.notify(Lyrics.publishMessage)
            else if (Lyrics.publishState === "failed") root.toast.showError(Lyrics.publishMessage, "", null)
        }
    }
    Connections {
        target: Player
        function onErrorOccurred(message) {
            root.toast.showError(message, Player.queuePosition + 1 < Player.queueLength ? qsTr("Next") : "", () => Player.next())
        }
        function onQueueChanged() {
            if (Player.canUndoClear)
                root.toast.show(qsTr("Queue cleared"), qsTr("Undo"), () => Player.undoClearQueue())
            else if (root.toast.text === qsTr("Queue cleared"))
                root.toast.hide()
        }
    }
    Connections {
        target: Library
        function onProblem(message) { root.toast.showError(message, "", null) }
    }
    Connections {
        target: Downloader
        function onFailed(title, reason) {
            if (root.app.section !== "downloads")
                root.toast.showError(qsTr("Download failed: %1 — %2").arg(title).arg(reason), qsTr("Show"), () => root.app.goTo("downloads"))
        }
    }
    Connections {
        target: FileOpener
        function onOpened(count, queued) {
            if (count === 0)
                root.toast.show(qsTr("Kaiku can't play those: no songs found"), "", null)
            else if (queued)
                root.toast.show(count === 1 ? qsTr("Added 1 song to the queue") : qsTr("Added %1 songs to the queue").arg(count), "", null)
            else
                root.toast.show(count === 1 ? qsTr("Playing 1 song") : qsTr("Playing %1 songs").arg(count), "", null)
        }
    }
    Connections {
        target: ArtistPictures
        function onLooked(artist, found, message) { if (!found) root.toast.show(message, "", null) }
    }
}
