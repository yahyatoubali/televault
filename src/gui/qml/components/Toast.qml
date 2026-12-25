import QtQuick
import QtQuick.Layouts
import ".."

Rectangle {
    id: root
    width: Math.min(460, toastRow.implicitWidth + 32)
    height: 44
    radius: Theme.radiusMd
    color: isError ? Theme.accentDanger : Theme.bgCard
    border.color: isError ? "transparent" : Theme.borderMedium
    opacity: 0.0

    property string message: ""
    property bool isError: false

    function show(text, error = false) {
        message = text;
        isError = error;
        anim.restart();
    }

    RowLayout {
        id: toastRow
        anchors.centerIn: parent
        spacing: 10

        Text {
            text: root.isError ? "⚠" : "✓"
            font.bold: true
            font.pixelSize: 15
            color: root.isError ? "#ffffff" : Theme.accentSuccess
        }

        Text {
            text: root.message
            font: Theme.fontBody
            color: root.isError ? "#ffffff" : Theme.textPrimary
            elide: Text.ElideRight
            Layout.maximumWidth: 380
        }
    }

    SequentialAnimation {
        id: anim
        NumberAnimation { target: root; property: "opacity"; to: 1.0; duration: 200 }
        PauseAnimation { duration: 3200 }
        NumberAnimation { target: root; property: "opacity"; to: 0.0; duration: 300 }
    }
}
