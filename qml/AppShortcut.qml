import QtQuick
import Kaiku.Native

// A shortcut whose keys come from the shortcuts page (see Shortcuts.cpp for the actions).
Shortcut {
    property string action
    sequence: Shortcuts.revision >= 0 ? Shortcuts.sequence(action) : ""
}
