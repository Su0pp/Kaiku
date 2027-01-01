import QtQuick
import QtQuick.Controls.Basic
import Kaiku.Native

// A seek bar in the shape of the song: one small bar per moment, as tall as the music is loud there. The part that was
// played is bright. Until a part has been analysed its bars are dots, then they grow.
//
// Used like PillSlider (it is a Slider).
Slider {
    id: s

    property color trackColor: Theme.cardHigh
    property color fillColor: Theme.primary
    property real barWidth: 3
    property real barGap: 2
    readonly property int bars: Math.max(1, Math.floor((availableWidth + barGap) / (barWidth + barGap)))
    readonly property real step: (availableWidth + barGap) / bars
    readonly property var levels: { Spectrum.waveRevision; return visible ? Spectrum.waveform(bars) : [] }

    implicitHeight: 44
    leftPadding: 0
    rightPadding: 0
    topPadding: 4
    bottomPadding: 4

    component Bars: Item {
        id: strip
        property color barColor
        width: s.availableWidth
        height: s.availableHeight
        Repeater {
            model: s.bars
            delegate: Rectangle {
                required property int index
                readonly property real level: s.levels[index] || 0
                x: Math.round(index * s.step)
                y: (strip.height - height) / 2
                width: s.barWidth
                height: Math.max(s.barWidth, Math.round(level * strip.height / 2) * 2)
                radius: width / 2
                color: strip.barColor
                Behavior on height { NumberAnimation { duration: 260; easing.type: Easing.OutCubic } }
            }
        }
    }

    background: Item {
        x: s.leftPadding
        y: s.topPadding
        width: s.availableWidth
        height: s.availableHeight
        // the two halves are cut where the song is, so moving on costs nothing but the two widths
        Item {
            x: s.visualPosition * parent.width
            width: parent.width - x
            height: parent.height
            clip: true
            Bars { x: -parent.x; barColor: s.trackColor }
        }
        Item {
            width: s.visualPosition * parent.width
            height: parent.height
            clip: true
            Bars { barColor: s.fillColor }
        }
    }
    handle: Rectangle {
        objectName: "waveHandle"
        x: s.leftPadding + s.visualPosition * s.availableWidth - width / 2
        y: s.topPadding + (s.availableHeight - height) / 2
        width: 3
        height: s.availableHeight + 4
        radius: width / 2
        color: s.fillColor
        // while the song just plays, the edge between the halves says enough
        opacity: s.enabled && (s.pressed || s.hovered || s.activeFocus) ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 120 } }
    }
}
