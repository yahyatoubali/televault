import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import ".."

Dialog {
    id: root
    width: Math.min(500, parent.width - 40)
    anchors.centerIn: parent
    modal: true
    dim: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    property string fileName: ""
    property string generatedLink: ""

    Connections {
        target: bridge
        function onShareLinkGenerated(link) {
            root.generatedLink = link;
        }
    }

    background: Rectangle {
        radius: Theme.radiusLg
        color: Theme.bgSecondary
        border.color: Theme.borderMedium
    }

    contentItem: ColumnLayout {
        spacing: 16

        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            Text { text: "🔗"; font.pixelSize: 22 }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Text { text: "Share Ephemeral Link"; font: Theme.fontTitle; color: Theme.textPrimary }
                Text { text: root.fileName; font: Theme.fontSmall; color: Theme.accent; elide: Text.ElideMiddle; Layout.fillWidth: true }
            }

            Rectangle {
                width: 28; height: 28; radius: 14; color: "transparent"
                Text { anchors.centerIn: parent; text: "✕"; font.pixelSize: 13; color: Theme.textSecondary }
                MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: root.close() }
            }
        }

        Rectangle { Layout.fillWidth: true; height: 1; color: Theme.borderSubtle }

        // Options
        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 4
                Text { text: "Link Expiration:"; font: Theme.fontSmall; color: Theme.textSecondary }

                ComboBox {
                    id: expiresBox
                    Layout.fillWidth: true
                    model: ["1h", "30m", "6h", "24h", "7d", "0 (Never)"]
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 4
                Text { text: "PIN Code (Optional):"; font: Theme.fontSmall; color: Theme.textSecondary }

                Rectangle {
                    Layout.fillWidth: true
                    height: 38
                    radius: Theme.radiusSm
                    color: Theme.bgCard
                    border.color: Theme.borderMedium

                    TextInput {
                        id: pinInput
                        anchors.fill: parent
                        anchors.margins: 10
                        color: Theme.textPrimary
                        font: Theme.fontCode
                        maximumLength: 6
                        verticalAlignment: TextInput.AlignVCenter
                    }
                }
            }
        }

        // Generated Link Display
        ColumnLayout {
            visible: root.generatedLink.length > 0
            spacing: 4
            Layout.fillWidth: true

            Text { text: "Generated Link (Copied to clipboard):"; font: Theme.fontSmall; color: Theme.accentSuccess }

            Rectangle {
                Layout.fillWidth: true
                height: 38
                radius: Theme.radiusSm
                color: Theme.bgCard
                border.color: Theme.borderMedium

                RowLayout {
                    anchors.fill: parent
                    anchors.margins: 10
                    spacing: 8

                    TextInput {
                        Layout.fillWidth: true
                        text: root.generatedLink
                        color: Theme.accent
                        font: Theme.fontCode
                        readOnly: true
                        selectByMouse: true
                    }

                    Text { text: "📋"; font.pixelSize: 14 }
                }

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: bridge.copyToClipboard(root.generatedLink)
                }
            }
        }

        // Actions
        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            Item { Layout.fillWidth: true }

            Rectangle {
                height: 38
                implicitWidth: genBtnRow.implicitWidth + 24
                radius: Theme.radiusSm
                color: genMouse.containsMouse ? Theme.accentHover : Theme.accent

                RowLayout {
                    id: genBtnRow
                    anchors.centerIn: parent
                    spacing: 6
                    Text { text: "🔗"; font.pixelSize: 12; color: "#0f172a" }
                    Text { text: "Generate Link"; font: Theme.fontHeading; color: "#0f172a" }
                }

                MouseArea {
                    id: genMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        var exp = expiresBox.currentText.split(" ")[0];
                        bridge.generateShareLink(root.fileName, exp, pinInput.text);
                    }
                }
            }
        }
    }
}
