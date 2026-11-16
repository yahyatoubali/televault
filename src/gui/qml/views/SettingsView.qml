import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import ".."

Flickable {
    id: root
    contentHeight: contentColumn.implicitHeight + 40
    clip: true

    ColumnLayout {
        id: contentColumn
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: 24
        spacing: 24

        // Section: Heading
        ColumnLayout {
            spacing: 4
            Text {
                text: "Vault & Application Settings"
                font: Theme.fontTitle
                color: Theme.textPrimary
            }
            Text {
                text: "Configure your Telegram storage channel, chunking parameters, and security policies"
                font: Theme.fontSmall
                color: Theme.textMuted
            }
        }

        // Section: Channel Setup
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: channelCol.implicitHeight + 32
            radius: Theme.radiusMd
            color: Theme.bgCard
            border.color: Theme.borderSubtle

            ColumnLayout {
                id: channelCol
                anchors.fill: parent
                anchors.margins: 16
                spacing: 12

                Text {
                    text: "Storage Channel Configuration"
                    font: Theme.fontHeading
                    color: Theme.textPrimary
                }

                Text {
                    text: "TeleVault stores your encrypted files across this Telegram channel ID. Get this ID via 'tvt setup' or from your private channel link."
                    font: Theme.fontSmall
                    color: Theme.textSecondary
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                }

                RowLayout {
                    spacing: 12
                    Layout.fillWidth: true

                    Rectangle {
                        Layout.preferredWidth: 320
                        height: 38
                        radius: Theme.radiusSm
                        color: Theme.bgSecondary
                        border.color: channelInput.activeFocus ? Theme.borderFocus : Theme.borderMedium

                        TextInput {
                            id: channelInput
                            anchors.fill: parent
                            anchors.margins: 10
                            text: bridge.channelId !== 0 ? bridge.channelId.toString() : ""
                            color: Theme.textPrimary
                            font: Theme.fontCode
                            selectByMouse: true
                            verticalAlignment: TextInput.AlignVCenter
                        }
                    }
                }
            }
        }

        // Section: Chunker & Performance
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: chunkerCol.implicitHeight + 32
            radius: Theme.radiusMd
            color: Theme.bgCard
            border.color: Theme.borderSubtle

            ColumnLayout {
                id: chunkerCol
                anchors.fill: parent
                anchors.margins: 16
                spacing: 16

                Text {
                    text: "Chunking & Performance"
                    font: Theme.fontHeading
                    color: Theme.textPrimary
                }

                // Chunk Size Option
                ColumnLayout {
                    spacing: 8
                    Text {
                        text: "File Slice Chunk Size"
                        font: Theme.fontSmall
                        color: Theme.textSecondary
                    }

                    RowLayout {
                        spacing: 8
                        property var sizes: [32, 64, 100, 256]
                        property int selectedSize: bridge.chunkSizeMb

                        Repeater {
                            model: parent.sizes
                            delegate: Rectangle {
                                height: 34
                                implicitWidth: sizeText.implicitWidth + 24
                                radius: Theme.radiusSm
                                color: parent.selectedSize === modelData ? Theme.accent : Theme.bgSecondary
                                border.color: parent.selectedSize === modelData ? "transparent" : Theme.borderMedium

                                Text {
                                    id: sizeText
                                    anchors.centerIn: parent
                                    text: modelData + " MB"
                                    font: parent.parent.selectedSize === modelData ? Theme.fontSmallBold : Theme.fontSmall
                                    color: parent.parent.selectedSize === modelData ? "#0f172a" : Theme.textPrimary
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: parent.parent.selectedSize = modelData
                                }
                            }
                        }
                    }
                }

                // Low-Resource Mode Toggle
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 16

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Text {
                            text: "Low-Resource Mode"
                            font: Theme.fontHeading
                            color: Theme.textPrimary
                        }
                        Text {
                            text: "Limits parallelism and memory usage for resource-constrained machines"
                            font: Theme.fontSmall
                            color: Theme.textSecondary
                        }
                    }

                    Switch {
                        id: lowResourceSwitch
                        checked: bridge.lowResourceMode
                    }
                }
            }
        }

        // Section: Cryptography & Security
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: cryptoCol.implicitHeight + 32
            radius: Theme.radiusMd
            color: Theme.bgCard
            border.color: Theme.borderSubtle

            ColumnLayout {
                id: cryptoCol
                anchors.fill: parent
                anchors.margins: 16
                spacing: 16

                Text {
                    text: "Security & Compression"
                    font: Theme.fontHeading
                    color: Theme.textPrimary
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 16

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Text {
                            text: "Client-Side AES-256-GCM Encryption"
                            font: Theme.fontHeading
                            color: Theme.textPrimary
                        }
                        Text {
                            text: "Encrypt all files and metadata before transmission. Plaintext never leaves your machine."
                            font: Theme.fontSmall
                            color: Theme.textSecondary
                        }
                    }

                    Switch {
                        id: encSwitch
                        checked: bridge.encryptionEnabled
                    }
                }

                Rectangle { Layout.fillWidth: true; height: 1; color: Theme.borderSubtle }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 16

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Text {
                            text: "Zstandard Streaming Compression"
                            font: Theme.fontHeading
                            color: Theme.textPrimary
                        }
                        Text {
                            text: "Compresses files prior to encryption; automatically bypassed for video and audio"
                            font: Theme.fontSmall
                            color: Theme.textSecondary
                        }
                    }

                    Switch {
                        id: compSwitch
                        checked: bridge.compressionEnabled
                    }
                }
            }
        }

        // Section: CLI Integration
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: cliCol.implicitHeight + 32
            radius: Theme.radiusMd
            color: Theme.bgCard
            border.color: Theme.borderSubtle

            ColumnLayout {
                id: cliCol
                anchors.fill: parent
                anchors.margins: 16
                spacing: 12

                Text {
                    text: "TeleVault CLI Engine"
                    font: Theme.fontHeading
                    color: Theme.textPrimary
                }

                Text {
                    text: "The GUI wraps this CLI binary to execute high-performance cryptographic and Telegram operations:"
                    font: Theme.fontSmall
                    color: Theme.textSecondary
                }

                Rectangle {
                    Layout.fillWidth: true
                    height: 38
                    radius: Theme.radiusSm
                    color: Theme.bgSecondary
                    border.color: Theme.borderMedium

                    RowLayout {
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 8

                        Text {
                            text: "⚡"
                            font.pixelSize: 12
                        }

                        TextInput {
                            id: cliInput
                            Layout.fillWidth: true
                            text: bridge.cliPath
                            color: Theme.accentSuccess
                            font: Theme.fontCode
                            selectByMouse: true
                            onEditingFinished: bridge.setCliPath(text)
                        }
                    }
                }
            }
        }

        // Save Button
        Rectangle {
            height: 40
            implicitWidth: saveRow.implicitWidth + 32
            radius: Theme.radiusSm
            color: saveMouse.containsMouse ? Theme.accentHover : Theme.accent

            RowLayout {
                id: saveRow
                anchors.centerIn: parent
                spacing: 8
                Text {
                    text: "💾"
                    font.pixelSize: 14
                }
                Text {
                    text: "Save Settings"
                    font: Theme.fontHeading
                    color: "#0f172a"
                }
            }

            MouseArea {
                id: saveMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: {
                    var chId = parseInt(channelInput.text) || 0;
                    var sz = chunkerCol.children[1].children[1].selectedSize || 256;
                    bridge.saveSettings(chId, sz, lowResourceSwitch.checked, encSwitch.checked, compSwitch.checked);
                }
            }
        }
    }
}
