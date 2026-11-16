import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import ".."

Rectangle {
    id: root
    width: 210
    color: Theme.bgSecondary

    property int activeIndex: 0
    signal tabSelected(int index)

    Rectangle {
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.right: parent.right
        width: 1
        color: Theme.borderSubtle
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.topMargin: 20
        anchors.bottomMargin: 20
        anchors.leftMargin: 12
        anchors.rightMargin: 12
        spacing: 6

        // Nav Item Helper
        component NavItem : Rectangle {
            id: navItem
            property int index: 0
            property string icon: ""
            property string title: ""
            property int badgeCount: 0

            Layout.fillWidth: true
            height: 40
            radius: Theme.radiusSm
            color: activeIndex === index
                   ? Theme.bgCard
                   : (itemMouse.containsMouse ? Theme.bgHover : "transparent")
            border.color: activeIndex === index ? Theme.borderMedium : "transparent"

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 12

                Text {
                    text: navItem.icon
                    font.pixelSize: 15
                    color: activeIndex === index ? Theme.accent : Theme.textSecondary
                }

                Text {
                    text: navItem.title
                    font: activeIndex === index ? Theme.fontBodyBold : Theme.fontBody
                    color: activeIndex === index ? Theme.textPrimary : Theme.textSecondary
                    Layout.fillWidth: true
                }

                Rectangle {
                    visible: navItem.badgeCount > 0
                    width: Math.max(20, badgeText.implicitWidth + 8)
                    height: 18
                    radius: 9
                    color: Theme.accent

                    Text {
                        id: badgeText
                        anchors.centerIn: parent
                        text: navItem.badgeCount
                        font: Theme.fontSmallBold
                        color: "#0f172a"
                    }
                }
            }

            MouseArea {
                id: itemMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: {
                    root.activeIndex = navItem.index;
                    root.tabSelected(navItem.index);
                }
            }
        }

        NavItem {
            index: 0
            icon: "📁"
            title: "Vault Files"
            badgeCount: 0
        }

        NavItem {
            index: 1
            icon: "⇅"
            title: "Transfers"
            badgeCount: transferModel.activeCount
        }

        NavItem {
            index: 2
            icon: "🗑"
            title: "Trash Bin"
            badgeCount: bridge.trashList.length
        }

        NavItem {
            index: 3
            icon: "⚙"
            title: "Settings"
            badgeCount: 0
        }

        Item { Layout.fillHeight: true }

        // Security / Vault Status Badge at Bottom
        Rectangle {
            Layout.fillWidth: true
            height: 64
            radius: Theme.radiusMd
            color: Theme.bgCard
            border.color: Theme.borderSubtle

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 10
                spacing: 4

                RowLayout {
                    spacing: 6
                    Text {
                        text: "🔒"
                        font.pixelSize: 12
                    }
                    Text {
                        text: "AES-256-GCM"
                        font: Theme.fontSmallBold
                        color: Theme.accentSuccess
                    }
                }

                Text {
                    text: "Zero-Knowledge Encryption"
                    font: Theme.fontSmall
                    color: Theme.textMuted
                }
            }
        }
    }
}
