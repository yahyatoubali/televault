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
                    text: "Encrypted Trash Bin"
                    font: Theme.fontTitle
                    color: Theme.textPrimary
                }
                Text {
                    text: bridge.trashList.length + " items in trash • Files can be restored to vault or purged"
                    font: Theme.fontSmall
                    color: Theme.textMuted
                }
            }

            Item { Layout.fillWidth: true }

            // Refresh Button
            Rectangle {
                width: 34
                height: 34
                radius: Theme.radiusSm
                color: refreshMouse.containsMouse ? Theme.bgHover : Theme.bgCard
                border.color: Theme.borderSubtle

                Text {
                    anchors.centerIn: parent
                    text: "↻"
                    font.pixelSize: 16
                    color: Theme.textSecondary
                }

                MouseArea {
                    id: refreshMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: bridge.refreshTrash()
                }
            }

            // Empty Trash Button
            Rectangle {
                height: 34
                implicitWidth: emptyRow.implicitWidth + 24
                radius: Theme.radiusSm
                color: emptyMouse.containsMouse ? Qt.rgba(244/255, 63/255, 94/255, 0.25) : Qt.rgba(244/255, 63/255, 94/255, 0.15)
                border.color: Qt.rgba(244/255, 63/255, 94/255, 0.4)
                visible: bridge.trashList.length > 0

                RowLayout {
                    id: emptyRow
                    anchors.centerIn: parent
                    spacing: 6
                    Text {
                        text: "🗑"
                        font.pixelSize: 12
                    }
                    Text {
                        text: "Empty Trash"
                        font: Theme.fontHeading
                        color: Theme.accentDanger
                    }
                }

                MouseArea {
                    id: emptyMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: bridge.emptyTrash()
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
            visible: bridge.trashList.length > 0

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 16
                spacing: 12

                Text {
                    text: "FILE NAME"
                    font: Theme.fontSmallBold
                    color: Theme.textMuted
                    Layout.fillWidth: true
                }
                Text {
                    text: "SIZE"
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

        // Trash List View
        ListView {
            id: trashListView
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: bridge.trashList
            spacing: 6

            delegate: Rectangle {
                width: trashListView.width
                height: 48
                radius: Theme.radiusSm
                color: rowMouse.containsMouse ? Theme.bgHover : Theme.bgCard
                border.color: Theme.borderSubtle

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 16
                    anchors.rightMargin: 16
                    spacing: 12

                    Text {
                        text: "🗑"
                        font.pixelSize: 14
                    }

                    Text {
                        text: modelData.name
                        font: Theme.fontBody
                        color: Theme.textPrimary
                        elide: Text.ElideMiddle
                        Layout.fillWidth: true
                    }

                    Text {
                        text: modelData.sizeFormatted
                        font: Theme.fontSmall
                        color: Theme.textSecondary
                        Layout.preferredWidth: 100
                    }

                    RowLayout {
                        Layout.preferredWidth: 160
                        spacing: 8
                        Layout.alignment: Qt.AlignRight

                        // Restore Button
                        Rectangle {
                            height: 28
                            implicitWidth: restoreRow.implicitWidth + 16
                            radius: 4
                            color: restoreMouse.containsMouse ? Theme.accent : Qt.rgba(56/255, 189/255, 248/255, 0.15)

                            RowLayout {
                                id: restoreRow
                                anchors.centerIn: parent
                                spacing: 4
                                Text {
                                    text: "↩"
                                    font.pixelSize: 12
                                    color: restoreMouse.containsMouse ? "#0f172a" : Theme.accent
                                }
                                Text {
                                    text: "Restore"
                                    font: Theme.fontSmall
                                    color: restoreMouse.containsMouse ? "#0f172a" : Theme.accent
                                }
                            }

                            MouseArea {
                                id: restoreMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: bridge.restoreFile(modelData.name)
                            }
                        }

                        // Permanently Purge Button
                        Rectangle {
                            width: 28
                            height: 28
                            radius: 4
                            color: purgeMouse.containsMouse ? Qt.rgba(244/255, 63/255, 94/255, 0.25) : "transparent"

                            Text {
                                anchors.centerIn: parent
                                text: "✕"
                                font.pixelSize: 12
                                color: Theme.accentDanger
                            }

                            ToolTip.visible: purgeMouse.containsMouse
                            ToolTip.text: "Permanently Delete"

                            MouseArea {
                                id: purgeMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: bridge.deleteFile(modelData.name, true)
                            }
                        }
                    }
                }

                MouseArea {
                    id: rowMouse
                    anchors.fill: parent
                    hoverEnabled: true
                }
            }

            // Empty State
            ColumnLayout {
                anchors.centerIn: parent
                visible: bridge.trashList.length === 0
                spacing: 12

                Text {
                    text: "✨"
                    font.pixelSize: 44
                    Layout.alignment: Qt.AlignHCenter
                }

                Text {
                    text: "Encrypted trash is empty"
                    font: Theme.fontHeading
                    color: Theme.textSecondary
                    Layout.alignment: Qt.AlignHCenter
                }

                Text {
                    text: "Deleted files will be safely held here before permanent purging"
                    font: Theme.fontSmall
                    color: Theme.textMuted
                    Layout.alignment: Qt.AlignHCenter
                }
            }
        }
    }
}
