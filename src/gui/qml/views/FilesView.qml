import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import ".."

Item {
    id: root

    signal requestDetails(string name)
    signal requestShare(string name)

    // File Dialog for Download Destination
    FolderDialog {
        id: downloadFolderDialog
        title: "Select Download Destination Folder"
        property string pendingFileName: ""
        onAccepted: {
            var path = selectedFolder.toString();
            if (path.startsWith("file://")) path = path.substring(7);
            bridge.downloadFile(pendingFileName, path);
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 20
        spacing: 16

        // Search & Category Filter Toolbar
        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            // Search Box
            Rectangle {
                Layout.preferredWidth: 260
                height: 38
                radius: Theme.radiusSm
                color: Theme.bgCard
                border.color: searchInput.activeFocus ? Theme.borderFocus : Theme.borderSubtle

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    spacing: 8

                    Text {
                        text: "🔍"
                        font.pixelSize: 12
                        color: Theme.textMuted
                    }

                    TextInput {
                        id: searchInput
                        Layout.fillWidth: true
                        color: Theme.textPrimary
                        font: Theme.fontBody
                        selectByMouse: true
                        verticalAlignment: TextInput.AlignVCenter
                        onTextChanged: fileModel.setSearchFilter(text)

                        Text {
                            anchors.fill: parent
                            verticalAlignment: Text.AlignVCenter
                            text: "Search files..."
                            font: Theme.fontBody
                            color: Theme.textMuted
                            visible: !searchInput.text && !searchInput.activeFocus
                        }
                    }

                    Text {
                        text: "✕"
                        font.pixelSize: 12
                        color: Theme.textMuted
                        visible: searchInput.text.length > 0
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: searchInput.text = ""
                        }
                    }
                }
            }

            // Category Filter Chips
            RowLayout {
                spacing: 6
                property var categories: [
                    { id: "all", label: "All" },
                    { id: "video", label: "Videos" },
                    { id: "image", label: "Images" },
                    { id: "document", label: "Documents" },
                    { id: "audio", label: "Audio" },
                    { id: "archive", label: "Archives" },
                    { id: "code", label: "Code" }
                ]

                Repeater {
                    model: parent.categories
                    delegate: Rectangle {
                        height: 32
                        implicitWidth: catText.implicitWidth + 20
                        radius: Theme.radiusSm
                        color: fileModel.categoryFilter === modelData.id
                               ? Theme.accent
                               : (catMouse.containsMouse ? Theme.bgHover : Theme.bgCard)
                        border.color: fileModel.categoryFilter === modelData.id ? "transparent" : Theme.borderSubtle

                        Text {
                            id: catText
                            anchors.centerIn: parent
                            text: modelData.label
                            font: fileModel.categoryFilter === modelData.id ? Theme.fontSmallBold : Theme.fontSmall
                            color: fileModel.categoryFilter === modelData.id ? "#0f172a" : Theme.textSecondary
                        }

                        MouseArea {
                            id: catMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: fileModel.setCategoryFilter(modelData.id)
                        }
                    }
                }
            }

            Item { Layout.fillWidth: true }

            // Sort Toggle
            Rectangle {
                height: 32
                implicitWidth: sortRow.implicitWidth + 18
                radius: Theme.radiusSm
                color: sortMouse.containsMouse ? Theme.bgHover : Theme.bgCard
                border.color: Theme.borderSubtle

                RowLayout {
                    id: sortRow
                    anchors.centerIn: parent
                    spacing: 6

                    Text {
                        text: "Sort: " + (fileModel.sortField === "size" ? "Size" : "Name") + (fileModel.sortAscending ? " ↑" : " ↓")
                        font: Theme.fontSmall
                        color: Theme.textSecondary
                    }
                }

                MouseArea {
                    id: sortMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        if (fileModel.sortField === "name") {
                            if (fileModel.sortAscending) fileModel.setSort("name", false);
                            else fileModel.setSort("size", false);
                        } else {
                            if (!fileModel.sortAscending) fileModel.setSort("size", true);
                            else fileModel.setSort("name", true);
                        }
                    }
                }
            }
        }

        // Table Header
        Rectangle {
            Layout.fillWidth: true
            height: 34
            radius: Theme.radiusSm
            color: Theme.bgSecondary
            border.color: Theme.borderSubtle

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 16
                spacing: 12

                Text {
                    text: "NAME"
                    font: Theme.fontSmallBold
                    color: Theme.textMuted
                    Layout.fillWidth: true
                }
                Text {
                    text: "SIZE"
                    font: Theme.fontSmallBold
                    color: Theme.textMuted
                    Layout.preferredWidth: 90
                }
                Text {
                    text: "ENCRYPTION"
                    font: Theme.fontSmallBold
                    color: Theme.textMuted
                    Layout.preferredWidth: 100
                }
                Text {
                    text: "ACTIONS"
                    font: Theme.fontSmallBold
                    color: Theme.textMuted
                    horizontalAlignment: Text.AlignRight
                    Layout.preferredWidth: 160
                }
            }
        }

        // Drop Area for Drag-and-Drop file uploads
        DropArea {
            id: dropZone
            Layout.fillWidth: true
            Layout.fillHeight: true

            onDropped: (drop) => {
                if (drop.hasUrls) {
                    for (var i = 0; i < drop.urls.length; ++i) {
                        var url = drop.urls[i].toString();
                        if (url.startsWith("file://")) url = url.substring(7);
                        bridge.uploadFile(url);
                    }
                }
            }

            // Drop Overlay Indicator
            Rectangle {
                anchors.fill: parent
                z: 100
                visible: dropZone.containsDrag
                radius: Theme.radiusMd
                color: Qt.rgba(56 / 255, 189 / 255, 248 / 255, 0.15)
                border.color: Theme.accent
                border.width: 2

                ColumnLayout {
                    anchors.centerIn: parent
                    spacing: 12
                    Text {
                        text: "📥"
                        font.pixelSize: 48
                        Layout.alignment: Qt.AlignHCenter
                    }
                    Text {
                        text: "Drop files to encrypt and upload to TeleVault"
                        font: Theme.fontHeading
                        color: Theme.accent
                        Layout.alignment: Qt.AlignHCenter
                    }
                }
            }

            // File List View
            ListView {
                id: fileListView
                anchors.fill: parent
                clip: true
                model: fileModel
                spacing: 4

                delegate: Rectangle {
                    id: fileRow
                    width: fileListView.width
                    height: 48
                    radius: Theme.radiusSm
                    color: rowMouse.containsMouse ? Theme.bgHover : Theme.bgCard
                    border.color: rowMouse.containsMouse ? Theme.borderMedium : Theme.borderSubtle

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 16
                        anchors.rightMargin: 16
                        spacing: 12

                        // File Type Icon
                        Rectangle {
                            width: 30
                            height: 30
                            radius: 6
                            color: {
                                switch (model.category) {
                                    case "video": return Qt.rgba(56/255, 189/255, 248/255, 0.15);
                                    case "image": return Qt.rgba(129/255, 140/255, 248/255, 0.15);
                                    case "document": return Qt.rgba(16/255, 185/255, 129/255, 0.15);
                                    case "audio": return Qt.rgba(245/255, 158/255, 11/255, 0.15);
                                    case "archive": return Qt.rgba(244/255, 63/255, 94/255, 0.15);
                                    default: return Qt.rgba(148/255, 163/255, 184/255, 0.15);
                                }
                            }

                            Text {
                                anchors.centerIn: parent
                                text: {
                                    switch (model.category) {
                                        case "video": return "🎬";
                                        case "image": return "🖼";
                                        case "document": return "📄";
                                        case "audio": return "🎵";
                                        case "archive": return "📦";
                                        case "code": return "💻";
                                        default: return "📁";
                                    }
                                }
                                font.pixelSize: 14
                            }
                        }

                        // File Name
                        Text {
                            text: model.name
                            font: Theme.fontBody
                            color: Theme.textPrimary
                            elide: Text.ElideMiddle
                            Layout.fillWidth: true
                        }

                        // Size
                        Text {
                            text: model.sizeFormatted
                            font: Theme.fontSmall
                            color: Theme.textSecondary
                            Layout.preferredWidth: 90
                        }

                        // Encryption Pill
                        Rectangle {
                            Layout.preferredWidth: 100
                            height: 22
                            radius: 11
                            color: Qt.rgba(16/255, 185/255, 129/255, 0.12)
                            border.color: Qt.rgba(16/255, 185/255, 129/255, 0.3)

                            RowLayout {
                                anchors.centerIn: parent
                                spacing: 4
                                Text {
                                    text: "🔒"
                                    font.pixelSize: 9
                                }
                                Text {
                                    text: "AES-256"
                                    font: Theme.fontSmall
                                    color: Theme.accentSuccess
                                }
                            }
                        }

                        // Actions Row
                        RowLayout {
                            Layout.preferredWidth: 160
                            spacing: 8
                            Layout.alignment: Qt.AlignRight

                            // Download Button
                            Rectangle {
                                width: 28
                                height: 28
                                radius: 4
                                color: dlMouse.containsMouse ? Theme.bgActive : "transparent"

                                Text {
                                    anchors.centerIn: parent
                                    text: "📥"
                                    font.pixelSize: 13
                                }

                                ToolTip.visible: dlMouse.containsMouse
                                ToolTip.text: "Download"

                                MouseArea {
                                    id: dlMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        downloadFolderDialog.pendingFileName = model.name;
                                        downloadFolderDialog.open();
                                    }
                                }
                            }

                            // Open/Preview Button
                            Rectangle {
                                width: 28
                                height: 28
                                radius: 4
                                color: openMouse.containsMouse ? Theme.bgActive : "transparent"

                                Text {
                                    anchors.centerIn: parent
                                    text: "👁"
                                    font.pixelSize: 13
                                }

                                ToolTip.visible: openMouse.containsMouse
                                ToolTip.text: "Preview / Open"

                                MouseArea {
                                    id: openMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: bridge.openFile(model.name)
                                }
                            }

                            // Info / Details Button
                            Rectangle {
                                width: 28
                                height: 28
                                radius: 4
                                color: infoMouse.containsMouse ? Theme.bgActive : "transparent"

                                Text {
                                    anchors.centerIn: parent
                                    text: "ℹ"
                                    font.pixelSize: 13
                                    color: Theme.accent
                                }

                                ToolTip.visible: infoMouse.containsMouse
                                ToolTip.text: "Details & Chunks"

                                MouseArea {
                                    id: infoMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: root.requestDetails(model.name)
                                }
                            }

                            // Share Link Button
                            Rectangle {
                                width: 28
                                height: 28
                                radius: 4
                                color: shareMouse.containsMouse ? Theme.bgActive : "transparent"

                                Text {
                                    anchors.centerIn: parent
                                    text: "🔗"
                                    font.pixelSize: 13
                                }

                                ToolTip.visible: shareMouse.containsMouse
                                ToolTip.text: "Share Link"

                                MouseArea {
                                    id: shareMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: root.requestShare(model.name)
                                }
                            }

                            // Trash Button
                            Rectangle {
                                width: 28
                                height: 28
                                radius: 4
                                color: rmMouse.containsMouse ? Theme.bgActive : "transparent"

                                Text {
                                    anchors.centerIn: parent
                                    text: "🗑"
                                    font.pixelSize: 13
                                    color: Theme.accentDanger
                                }

                                ToolTip.visible: rmMouse.containsMouse
                                ToolTip.text: "Move to Trash"

                                MouseArea {
                                    id: rmMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: bridge.deleteFile(model.name, false)
                                }
                            }
                        }
                    }

                    MouseArea {
                        id: rowMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton
                        onDoubleClicked: bridge.openFile(model.name)
                    }
                }

                // Empty State Indicator
                ColumnLayout {
                    anchors.centerIn: parent
                    visible: fileModel.count === 0 && !bridge.isRefreshing
                    spacing: 12

                    Text {
                        text: "📦"
                        font.pixelSize: 44
                        Layout.alignment: Qt.AlignHCenter
                    }

                    Text {
                        text: searchInput.text.length > 0 ? "No files match your search" : "Your TeleVault is empty"
                        font: Theme.fontHeading
                        color: Theme.textSecondary
                        Layout.alignment: Qt.AlignHCenter
                    }

                    Text {
                        text: "Drag and drop files here, or click 'Upload File' above"
                        font: Theme.fontSmall
                        color: Theme.textMuted
                        Layout.alignment: Qt.AlignHCenter
                    }
                }
            }
        }
    }
}
