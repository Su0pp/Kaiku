import QtQuick

// A shortcut whose keys come from the shortcuts page (see Shortcuts.cpp for the actions).
Shortcut {
    property string action
    sequence: shortcuts.revision >= 0 ? shortcuts.sequence(action) : ""
}
