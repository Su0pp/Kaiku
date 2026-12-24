pragma Singleton
import QtQuick

// Tokyo Night palette, Material 3 Expressive proportions (big radii, tonal
// containers, pill shapes).
QtObject {
    // surfaces, darkest to lightest
    readonly property color bg: "#16161e"
    readonly property color surface: "#1a1b26"
    readonly property color card: "#1f2335"
    readonly property color cardHigh: "#292e42"
    readonly property color outline: "#3b4261"

    // text
    readonly property color text: "#c0caf5"
    readonly property color textDim: "#a9b1d6"
    readonly property color textMuted: "#565f89"

    // accents: Tokyo Night's, or the playing cover's (Main.qml fills in the cover* ones)
    property bool coverOn: false
    property color coverPrimary: "#7aa2f7"
    property color coverContainer: "#33467c"
    property color coverTertiary: "#bb9af7"
    Behavior on coverPrimary { ColorAnimation { duration: 500 } }
    Behavior on coverContainer { ColorAnimation { duration: 500 } }
    Behavior on coverTertiary { ColorAnimation { duration: 500 } }
    readonly property color primary: coverOn ? coverPrimary : "#7aa2f7"
    readonly property color textOnPrimary: "#16161e"
    readonly property color primaryContainer: coverOn ? coverContainer : "#33467c"
    readonly property color tertiary: coverOn ? coverTertiary : "#bb9af7"
    readonly property color error: "#f7768e"

    // shapes
    readonly property int radiusS: 12
    readonly property int radiusM: 20
    readonly property int radiusL: 28
    readonly property int radiusXL: 36

    // Weights to use: Normal, Medium and Bold. Google Sans is often installed without a semi-bold, and then Font.DemiBold
    // comes out as Medium with one version of Qt and as Bold with another.
    readonly property string fontFamily: "Google Sans"

    // Pixels scrolled per mouse-wheel notch in every list and grid (a row is
    // 64 px). Qt's own wheel handling moved only ~15 px per notch.
    readonly property real wheelStep: 120
    // How long a mouse-wheel notch takes to glide to its place (ms; 0 = jump)
    readonly property int scrollDuration: 220

    function alpha(c, a) {
        return Qt.rgba(c.r, c.g, c.b, a)
    }

    // 1500000 -> "25 min", 3900000 -> "1 hr 5 min", 40000 -> "< 1 min"
    function fmtLong(ms) {
        var minutes = Math.round(ms / 60000)
        if (minutes < 1)
            return "< 1 min"
        var h = Math.floor(minutes / 60)
        var m = minutes % 60
        if (h === 0)
            return m + " min"
        return h + " hr" + (m > 0 ? " " + m + " min" : "")
    }

    // "3 albums · 5 singles"; `all` counts both
    function releases(all, singles) {
        const albums = all - singles
        const parts = []
        if (albums > 0 || singles === 0)
            parts.push(albums === 1 ? qsTr("1 album") : qsTr("%1 albums").arg(albums))
        if (singles > 0)
            parts.push(singles === 1 ? qsTr("1 single") : qsTr("%1 singles").arg(singles))
        return parts.join(" · ")
    }
    function songs(n) {
        return n + (n === 1 ? " song" : " songs")
    }

    // 83000 -> "1:23", 3723000 -> "1:02:03"
    // 1.25 -> "1.25×", 1 -> "1×", 0.5 -> "0.5×"
    function speedText(v) {
        return (Math.round(v * 100) / 100).toString() + "×"
    }
    function fmt(ms) {
        var total = Math.max(0, Math.floor(ms / 1000))
        var h = Math.floor(total / 3600)
        var m = Math.floor((total % 3600) / 60)
        var s = total % 60
        var ss = (s < 10 ? "0" : "") + s
        if (h > 0)
            return h + ":" + (m < 10 ? "0" : "") + m + ":" + ss
        return m + ":" + ss
    }
}
