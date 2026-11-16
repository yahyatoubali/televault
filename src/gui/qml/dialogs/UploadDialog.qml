import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import ".."

Dialog {
    id: root
    width: Math.min(540, parent.width - 40)
    anchors.centerIn: parent
    modal: true
    dim: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    property string selectedPath: ""
    property bool isDirectory: false

    FileDialog {
        id: pickFileDialog
        title: "Select File to Encrypt & Upload"
        onAccepted: {
            var path = selectedFile.toString();
            if (path.startsWith("file://")) path = path.substring(7);
            root.selectedPath = path;
            root.isDirectory = false;
        }
    }

    FolderDialog {
        id: pickFolderDialog
        title: "Select Directory to Upload Recursively"
        onAccepted: {
            var path = selectedFolder.toString();
            if (path.startsWith("file://")) path = path.substring(7);
            root.selectedPath = path;
            root.isDirectory = true;
        }
    }

    background: Rectangle {
        radius: Theme.radiusLg
        color: Theme.bgSecondary
        border.color: Theme.borderMedium
    }

    contentItem: ColumnLayout {
        spacing: 16

        // Title
        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            Text { text: "⬆"; font.pixelSize: 22; color: Theme.accent }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Text { text: "Upload to TeleVault"; font: Theme.fontTitle; color: Theme.textPrimary }
                Text { text: "Files are sliced, compressed, and encrypted with AES-256-GCM"; font: Theme.fontSmall; color: Theme.textMuted }
            }

            Rectangle {
                width: 28; height: 28; radius: 14; color: "transparent"
                Text { anchors.centerIn: parent; text: "✕"; font.pixelSize: 13; color: Theme.textSecondary }
                MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: root.close() }
            }
        }

        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.borderSubtle }

        // Selected Path Display & Buttons
        ColumnLayout {
            spacing: 8
            Layout.fillWidth: true

            Text { text: "Target File / Directory:"; font: Theme.fontSmall; color: Theme.textSecondary }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Rectangle {
                    Layout.fillWidth: true
                    height: 38
                    radius: Theme.radiusSm
                    color: Theme.bgCard
                    border.color: Theme.borderMedium

                    TextInput {
                        id: pathInput
                        anchors.fill: parent
                        anchors.margins: 10
                        text: root.selectedPath
                        color: Theme.textPrimary
                        font: Theme.fontCode
                        selectByMouse: true
                        readOnly: true
                        verticalAlignment: TextInput.AlignVCenter

                        Text {
                            anchors.fill: parent
                            verticalAlignment: Text.AlignVCenter
                            text: "No file selected yet..."
                            font: Theme.fontBody
                            color: Theme.textMuted
                            visible: !root.selectedPath
                        }
                    }
                }

                Rectangle {
                    height: 38
                    implicitWidth: chooseFileRow.implicitWidth + 20
                    radius: Theme.radiusSm
                    color: chooseFileMouse.containsMouse ? Theme.bgHover : Theme.bgCard
                    border.color: Theme.borderMedium

                    RowLayout {
                        id: chooseFileRow
                        anchors.centerIn: parent
                        Text { text: "Choose File"; font: Theme.fontSmall; color: Theme.textPrimary }
                    }

                    MouseArea {
                        id: chooseFileMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: pickFileDialog.open()
                    }
                }

                Rectangle {
                    height: 38
                    implicitWidth: chooseDirRow.implicitWidth + 20
                    radius: Theme.radiusSm
                    color: chooseDirMouse.containsMouse ? Theme.bgHover : Theme.bgCard
                    border.color: Theme.borderMedium

                    RowLayout {
                        id: chooseDirRow
                        anchors.centerIn: parent
                        Text { text: "Folder"; font: Theme.fontSmall; color: Theme.textSecondary }
                    }

                    MouseArea {
                        id: chooseDirMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: pickFolderDialog.open()
                    }
                }
            }
        }

        // Optional Password
        ColumnLayout {
            spacing: 6
            Layout.fillWidth: true

            Text { text: "Encryption Password (Optional):"; font: Theme.fontSmall; color: Theme.textSecondary }

            Rectangle {
                Layout.fillWidth: true
                height: 38
                radius: Theme.radiusSm
                color: Theme.bgCard
                border.color: pwInput.activeFocus ? Theme.borderFocus : Theme.borderMedium

                TextInput {
                    id: pwInput
                    anchors.fill: parent
                    anchors.margins: 10
                    echoMode: TextInput.Password
                    color: Theme.textPrimary
                    font: Theme.fontCode
                    selectByMouse: true
                    verticalAlignment: TextInput.AlignVCenter

                    Text {
                        anchors.fill: parent
                        verticalAlignment: Text.AlignVCenter
                        text: "Leave blank to use default configured vault password"
                        font: Theme.fontSmall
                        color: Theme.textMuted
                        visible: !pwInput.text && !pwInput.activeFocus
                    }
                }
            }
        }

        // Low Resource Toggle
        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            Text {
                text: "Enable Low-Resource Mode for this transfer"
                font: Theme.fontSmall
                color: Theme.textSecondary
                Layout.fillWidth: true
            }
            Switch {
                id: lowResSwitch
                checked: bridge.lowResourceMode
            }
        }

        // Actions
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 8
            spacing: 12

            Item { Layout.fillWidth: true }

            Rectangle {
                height: 38
                implicitWidth: cancelRow.implicitWidth + 24
                radius: Theme.radiusSm
                color: Theme.bgCard
                border.color: Theme.borderMedium

                RowLayout {
                    id: cancelRow
                    anchors.centerIn: parent
                    Text { text: "Cancel"; font: Theme.fontBody; color: Theme.textSecondary }
                }

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.close()
                }
            }

            Rectangle {
                height: 38
                implicitWidth: uploadBtnRow.implicitWidth + 28
                radius: Theme.radiusSm
                color: !root.selectedPath ? Theme.bgCard : (startUploadMouse.containsMouse ? Theme.accentHover : Theme.accent)
                border.color: !root.selectedPath ? Theme.borderSubtle : "transparent"

                RowLayout {
                    id: uploadBtnRow
                    anchors.centerIn: parent
                    spacing: 6
                    Text { text: "⬆"; font.pixelSize: 13; color: !root.selectedPath ? Theme.textMuted : "#0f172a" }
                    Text { text: "Start Upload"; font: Theme.fontHeading; color: !root.selectedPath ? Theme.textMuted : "#0f172a" }
                }

                MouseArea {
                    id: startUploadMouse
                    anchors.fill: parent
                    enabled: root.selectedPath.length > 0
                    cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                    onClicked: {
                        if (root.isDirectory) {
                            bridge.uploadDirectory(root.selectedPath, pwInput.text, lowResSwitch.checked);
                        } else {
                            bridge.uploadFile(root.selectedPath, pwInput.text, lowResSwitch.checked);
                        }
                        root.close();
                    }
                }
            }
        }
    }
}
