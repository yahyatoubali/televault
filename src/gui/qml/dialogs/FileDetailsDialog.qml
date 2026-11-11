import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import ".."

Dialog {
    id: root
    width: Math.min(680, parent.width - 40)
    height: Math.min(560, parent.height - 40)
    anchors.centerIn: parent
    modal: true
    dim: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    property string fileName: ""
    property var details: ({})

    background: Rectangle {
        radius: Theme.radiusLg
        color: Theme.bgSecondary
        border.color: Theme.borderMedium
    }

    contentItem: ColumnLayout {
        spacing: 16

        // Header
        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            Text {
                text: "📄"
                font.pixelSize: 22
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Text {
                    text: root.fileName
                    font: Theme.fontTitle
                    color: Theme.textPrimary
                    elide: Text.ElideMiddle
                    Layout.fillWidth: true
                }
                Text {
                    text: "Vault File Metadata & Cryptographic Integrity"
                    font: Theme.fontSmall
                    color: Theme.textMuted
                }
            }

            Rectangle {
                width: 28
                height: 28
                radius: 14
                color: closeMouse.containsMouse ? Theme.bgHover : "transparent"

                Text {
                    anchors.centerIn: parent
                    text: "✕"
                    font.pixelSize: 13
                    color: Theme.textSecondary
                }

                MouseArea {
                    id: closeMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.close()
                }
            }
        }

        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.borderSubtle }

        // Metadata grid
        GridLayout {
            columns: 2
            rowSpacing: 10
            columnSpacing: 16
            Layout.fillWidth: true

            Text { text: "Size:"; font: Theme.fontSmall; color: Theme.textMuted }
            Text {
                text: root.details.size ? bridge.formatSize(root.details.size) + " (" + root.details.size + " bytes)" : "Unknown"
                font: Theme.fontBody
                color: Theme.textPrimary
            }

            Text { text: "Blake3 Hash:"; font: Theme.fontSmall; color: Theme.textMuted }
            RowLayout {
                spacing: 8
                Text {
                    text: root.details.hash || "Not loaded"
                    font: Theme.fontCode
                    color: Theme.accent
                    elide: Text.ElideMiddle
                    Layout.maximumWidth: 420
                }
                Rectangle {
                    width: 22
                    height: 22
                    radius: 4
                    color: copyMouse.containsMouse ? Theme.bgHover : "transparent"
                    visible: root.details.hash !== undefined

                    Text { anchors.centerIn: parent; text: "📋"; font.pixelSize: 11 }
                    ToolTip.visible: copyMouse.containsMouse
                    ToolTip.text: "Copy Hash"
                    MouseArea {
                        id: copyMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: bridge.copyToClipboard(root.details.hash)
                    }
                }
            }

            Text { text: "Encryption:"; font: Theme.fontSmall; color: Theme.textMuted }
            Text {
                text: "AES-256-GCM (Argon2id KDF)"
                font: Theme.fontBody
                color: Theme.accentSuccess
            }

            Text { text: "Compression:"; font: Theme.fontSmall; color: Theme.textMuted }
            Text {
                text: root.details.compressed ? "Zstandard (Active)" : "None / Bypassed"
                font: Theme.fontBody
                color: Theme.textPrimary
            }

            Text { text: "Total Chunks:"; font: Theme.fontSmall; color: Theme.textMuted }
            Text {
                text: root.details.chunks ? root.details.chunks.length.toString() : "1"
                font: Theme.fontBody
                color: Theme.textPrimary
            }
        }

        // Chunks Breakdown
        Text {
            text: "Storage Chunks Mapping"
            font: Theme.fontHeading
            color: Theme.textPrimary
            Layout.topMargin: 8
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            radius: Theme.radiusSm
            color: Theme.bgCard
            border.color: Theme.borderSubtle
            clip: true

            ListView {
                anchors.fill: parent
                anchors.margins: 8
                spacing: 4
                model: root.details.chunks || []

                delegate: Rectangle {
                    width: parent.width
                    height: 32
                    radius: 4
                    color: Theme.bgSecondary

                    RowLayout {
                        anchors.fill: parent
                        anchors.margins: 8
                        spacing: 12

                        Text {
                            text: "Chunk " + modelData.index
                            font: Theme.fontSmallBold
                            color: Theme.accent
                        }

                        Text {
                            text: bridge.formatSize(modelData.size || 0)
                            font: Theme.fontSmall
                            color: Theme.textSecondary
                        }

                        Item { Layout.fillWidth: true }

                        Text {
                            text: "Msg ID: " + (modelData.message_id || 0)
                            font: Theme.fontCode
                            color: Theme.textMuted
                        }
                    }
                }
            }
        }

        // Bottom Actions
        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            Rectangle {
                height: 36
                implicitWidth: verifyRow.implicitWidth + 24
                radius: Theme.radiusSm
                color: verifyMouse.containsMouse ? Theme.bgHover : Theme.bgCard
                border.color: Theme.borderMedium

                RowLayout {
                    id: verifyRow
                    anchors.centerIn: parent
                    spacing: 6
                    Text { text: "✓"; font.pixelSize: 13; color: Theme.accentSuccess }
                    Text { text: "Verify Integrity"; font: Theme.fontBody; color: Theme.textPrimary }
                }

                MouseArea {
                    id: verifyMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: bridge.verifyFile(root.fileName)
                }
            }

            Item { Layout.fillWidth: true }

            Rectangle {
                height: 36
                implicitWidth: closeBtnRow.implicitWidth + 24
                radius: Theme.radiusSm
                color: Theme.bgCard
                border.color: Theme.borderMedium

                RowLayout {
                    id: closeBtnRow
                    anchors.centerIn: parent
                    Text { text: "Close"; font: Theme.fontBody; color: Theme.textPrimary }
                }

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.close()
                }
            }
        }
    }
}
