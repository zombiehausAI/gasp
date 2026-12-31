import QtQuick

// Qt Quick has no clipboard of its own; a hidden text field reaches it.
TextEdit {
    visible: false
    function put(value) {
        text = value
        selectAll()
        copy()
    }
}
