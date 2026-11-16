import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import ".."

Item {
    id: root

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 20
        spacing: 16

        // Top Toolbar
        RowLayout {
            Layout.fillWidth: true

            ColumnLayout {
                spacing: 2
                Text {
                    text: "Transfers Queue"
                    font: Theme.fontTitle
                    color: Theme.textPrimary
                }
                Text {
                    text: transferModel.activeCount + " active, " + transferModel.totalCount + " total transfers"
                    font: Theme.fontSmall
                    color: Theme.textMuted
                }
            }

            Item { Layout.fillWidth: true }

            // Clear Completed Button
            Rectangle {
                height: 32
                implicitWidth: clearText.implicitWidth + 24
                radius: Theme.radiusSm
                color: clearMouse.containsMouse ? Theme.bgHover : Theme.bgCard
                border.color: Theme.borderSubtle
                visible: transferModel.totalCount > transferModel.activeCount

                Text {
                    id: clearText
                    anchors.centerIn: parent
                    text: "Clear Completed"
                    font: Theme.fontSmall
                    color: Theme.textSecondary
                }

                MouseArea {
                    id: clearMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: transferModel.clearCompleted()
                }
            }
        }

        // Transfers List
        ListView {
            id: transferListView
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: transferModel
            spacing: 8

            delegate: Rectangle {
                width: transferListView.width
                height: 72
                radius: Theme.radiusMd
                color: Theme.bgCard
                border.color: Theme.borderSubtle

                RowLayout {
                    anchors.fill: parent
                    anchors.margins: 14
                    spacing: 14

                    // Direction Icon
                    Rectangle {
                        width: 40
                        height: 40
                        radius: Theme.radiusSm
                        color: model.type === "Upload"
                               ? Qt.rgba(56/255, 189/255, 248/255, 0.15)
                               : Qt.rgba(16/255, 185/255, 129/255, 0.15)

                        Text {
                            anchors.centerIn: parent
                            text: model.type === "Upload" ? "⬆" : "⬇"
                            font.pixelSize: 18
                            color: model.type === "Upload" ? Theme.accent : Theme.accentSuccess
                        }
                    }

                    // Info & Progress Bar
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 6

                        RowLayout {
                            Layout.fillWidth: true

                            Text {
                                text: model.name
                                font: Theme.fontHeading
                                color: Theme.textPrimary
                                elide: Text.ElideMiddle
                                Layout.fillWidth: true
                            }

                            Text {
                                text: model.speed.length > 0 ? (model.speed + " • " + model.message) : model.message
                                font: Theme.fontSmall
                                color: Theme.textSecondary
                            }
                        }

                        // Progress bar
                        Rectangle {
                            Layout.fillWidth: true
                            height: 6
                            radius: 3
                            color: Theme.bgSecondary

                            Rectangle {
                                width: Math.max(0, Math.min(parent.width, parent.width * (model.progress / 100.0)))
                                height: parent.height
                                radius: 3
                                color: {
                                    if (model.status === "Completed") return Theme.accentSuccess;
                                    if (model.status === "Failed") return Theme.accentDanger;
                                    if (model.status === "Cancelled") return Theme.textMuted;
                                    return Theme.accent;
                                }

                                Behavior on width {
                                    NumberAnimation { duration: 250; easing.type: Easing.OutQuad }
                                }
                            }
                        }
                    }

                    // Status Pill / Cancel Button
                    RowLayout {
                        spacing: 8

                        Rectangle {
                            height: 26
                            implicitWidth: statusText.implicitWidth + 18
                            radius: 13
                            color: {
                                switch (model.status) {
                                    case "Completed": return Qt.rgba(16/255, 185/255, 129/255, 0.15);
                                    case "Failed": return Qt.rgba(244/255, 63/255, 94/255, 0.15);
                                    case "Cancelled": return Qt.rgba(100/255, 116/255, 139/255, 0.15);
                                    default: return Qt.rgba(56/255, 189/255, 248/255, 0.15);
                                }
                            }

                            Text {
                                id: statusText
                                anchors.centerIn: parent
                                text: model.status
                                font: Theme.fontSmallBold
                                color: {
                                    switch (model.status) {
                                        case "Completed": return Theme.accentSuccess;
                                        case "Failed": return Theme.accentDanger;
                                        case "Cancelled": return Theme.textMuted;
                                        default: return Theme.accent;
                                    }
                                }
                            }
                        }

                        // Cancel button if active
                        Rectangle {
                            visible: model.status === "Active" || model.status === "Queued"
                            width: 26
                            height: 26
                            radius: 13
                            color: cancelMouse.containsMouse ? Theme.accentDanger : Theme.bgHover

                            Text {
                                anchors.centerIn: parent
                                text: "✕"
                                font.pixelSize: 11
                                color: cancelMouse.containsMouse ? "#ffffff" : Theme.textSecondary
                            }

                            MouseArea {
                                id: cancelMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: transferModel.cancelTransfer(model.id)
                            }
                        }

                        // Show in Folder button if download completed
                        Rectangle {
                            visible: model.status === "Completed" && model.type === "Download"
                            width: 26
                            height: 26
                            radius: 13
                            color: folderMouse.containsMouse ? Theme.accent : Theme.bgHover

                            Text {
                                anchors.centerIn: parent
                                text: "📂"
                                font.pixelSize: 12
                            }

                            MouseArea {
                                id: folderMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: bridge.showInFolder(model.path)
                            }
                        }
                    }
                }
            }

            // Empty State
            ColumnLayout {
                anchors.centerIn: parent
                visible: transferModel.totalCount === 0
                spacing: 12

                Text {
                    text: "⇅"
                    font.pixelSize: 44
                    color: Theme.textMuted
                    Layout.alignment: Qt.AlignHCenter
                }

                Text {
                    text: "No active transfers"
                    font: Theme.fontHeading
                    color: Theme.textSecondary
                    Layout.alignment: Qt.AlignHCenter
                }

                Text {
                    text: "Uploaded and downloaded files will appear here"
                    font: Theme.fontSmall
                    color: Theme.textMuted
                    Layout.alignment: Qt.AlignHCenter
                }
            }
        }
    }
}
