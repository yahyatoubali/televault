import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window

import "components"
import "views"
import "dialogs"

ApplicationWindow {
    id: window
    width: 1080
    height: 720
    minimumWidth: 880
    minimumHeight: 540
    visible: true
    title: "TeleVault"
    color: Theme.bgPrimary

    // Dialog Instances
    UploadDialog {
        id: uploadDialog
    }

    FileDetailsDialog {
        id: fileDetailsDialog
    }

    ShareDialog {
        id: shareDialog
    }

    // Connections to bridge signals
    Connections {
        target: bridge
        function onToastRequested(text, isError) {
            toast.show(text, isError);
        }
        function onFileDetailsReceived(details) {
            fileDetailsDialog.details = details;
            fileDetailsDialog.open();
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Top Header
        Header {
            Layout.fillWidth: true
            onUploadFileRequested: {
                uploadDialog.selectedPath = "";
                uploadDialog.isDirectory = false;
                uploadDialog.open();
            }
            onUploadFolderRequested: {
                uploadDialog.selectedPath = "";
                uploadDialog.isDirectory = true;
                uploadDialog.open();
            }
            onRefreshRequested: {
                bridge.refreshAll();
            }
        }

        // Main Body: Sidebar + Views
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            Sidebar {
                id: sidebar
                Layout.fillHeight: true
                onTabSelected: (index) => {
                    contentStack.currentIndex = index;
                }
            }

            StackLayout {
                id: contentStack
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: 0

                FilesView {
                    onRequestDetails: (name) => {
                        fileDetailsDialog.fileName = name;
                        fileDetailsDialog.details = ({});
                        bridge.fetchFileDetails(name);
                    }
                    onRequestShare: (name) => {
                        shareDialog.fileName = name;
                        shareDialog.generatedLink = "";
                        shareDialog.open();
                    }
                }

                TransfersView {}

                TrashView {}

                SettingsView {}
            }
        }
    }

    // Global Toast Notification
    Toast {
        id: toast
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 24
        z: 999
    }
}
