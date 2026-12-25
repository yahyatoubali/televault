import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import ".."

Rectangle {
    id: root
    height: 64
    color: Theme.bgSecondary

    signal uploadFileRequested()
    signal uploadFolderRequested()
    signal refreshRequested()

    Rectangle {
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        height: 1
        color: Theme.borderSubtle
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 20
        anchors.rightMargin: 20
        spacing: 16

        // Logo & Title
        RowLayout {
            spacing: 10
            Image {
                source: "qrc:/resources/televault-gui.svg"
                sourceSize.width: 32
                sourceSize.height: 32
                fillMode: Image.PreserveAspectFit
            }

            ColumnLayout {
                spacing: 0
                Text {
                    text: "TeleVault"
                    font: Theme.fontTitle
                    color: Theme.textPrimary
                }
                Text {
                    text: "Encrypted Cloud Storage"
                    font: Theme.fontSmall
                    color: Theme.textMuted
                }
            }
        }

        Item { Layout.fillWidth: true }

        // Channel Pill
        Rectangle {
            height: 32
            implicitWidth: channelRow.implicitWidth + 24
            radius: Theme.radiusMd
            color: Theme.bgCard
            border.color: Theme.borderSubtle

            RowLayout {
                id: channelRow
                anchors.centerIn: parent
                spacing: 6

                Rectangle {
                    width: 7
                    height: 7
                    radius: 3.5
                    color: bridge.channelId !== 0 ? Theme.accentSuccess : Theme.accentWarning
                }

                Text {
                    text: bridge.channelId !== 0 ? ("Channel: " + bridge.channelId) : "No Channel Configured"
                    font: Theme.fontSmall
                    color: Theme.textSecondary
                }
            }
        }

        // Storage / Stats Pill
        Rectangle {
            height: 32
            implicitWidth: statsRow.implicitWidth + 24
            radius: Theme.radiusMd
            color: Theme.bgCard
            border.color: Theme.borderSubtle

            RowLayout {
                id: statsRow
                anchors.centerIn: parent
                spacing: 8

                Text {
                    text: bridge.totalFiles + " files"
                    font: Theme.fontSmall
                    color: Theme.textPrimary
                }

                Text {
                    text: "•"
                    font: Theme.fontSmall
                    color: Theme.textMuted
                }

                Text {
                    text: bridge.totalSizeFormatted + " used"
                    font: Theme.fontSmall
                    color: Theme.accent
                }
            }
        }

        // Account Pill
        Rectangle {
            height: 32
            implicitWidth: accountRow.implicitWidth + 20
            radius: Theme.radiusMd
            color: Theme.bgCard
            border.color: Theme.borderSubtle

            RowLayout {
                id: accountRow
                anchors.centerIn: parent
                spacing: 6

                Rectangle {
                    width: 8
                    height: 8
                    radius: 4
                    color: bridge.authenticated ? Theme.accentSuccess : Theme.accentDanger
                }

                Text {
                    text: bridge.authenticated
                          ? (bridge.username.length > 0 ? ("@" + bridge.username) : ("ID: " + bridge.userId))
                          : "Not Connected"
                    font: Theme.fontSmall
                    color: bridge.authenticated ? Theme.textPrimary : Theme.accentDanger
                }
            }
        }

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
                font.pixelSize: 18
                color: bridge.isRefreshing ? Theme.accent : Theme.textSecondary
                rotation: bridge.isRefreshing ? refreshAnim.angle : 0

                NumberAnimation on rotation {
                    id: refreshAnim
                    property real angle: 0
                    running: bridge.isRefreshing
                    loops: Animation.Infinite
                    from: 0
                    to: 360
                    duration: 800
                }
            }

            MouseArea {
                id: refreshMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.refreshRequested()
            }
        }

        // Upload Button (Primary)
        Rectangle {
            height: 34
            implicitWidth: uploadRow.implicitWidth + 24
            radius: Theme.radiusSm
            color: uploadMouse.containsMouse ? Theme.accentHover : Theme.accent

            RowLayout {
                id: uploadRow
                anchors.centerIn: parent
                spacing: 6
                Text {
                    text: "+"
                    font.bold: true
                    font.pixelSize: 15
                    color: "#0f172a"
                }
                Text {
                    text: "Upload File"
                    font: Theme.fontHeading
                    color: "#0f172a"
                }
            }

            MouseArea {
                id: uploadMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.uploadFileRequested()
            }
        }
    }
}
