#include <QApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QIcon>
#include <QQuickStyle>

#include "cli_bridge.hpp"
#include "file_list_model.hpp"
#include "transfer_model.hpp"

int main(int argc, char** argv) {
    QApplication app(argc, argv);

    app.setApplicationName("TeleVault");
    app.setApplicationDisplayName("TeleVault");
    app.setOrganizationName("TeleVault");
    app.setOrganizationDomain("televault.local");
    app.setApplicationVersion(TELEVAULT_VERSION);
    app.setWindowIcon(QIcon(":/resources/televault-gui.svg"));

    // Modern Quick Controls 2 Style
    QQuickStyle::setStyle("Basic");

    qmlRegisterType<tv::gui::VaultFileListModel>("TeleVault", 1, 0, "VaultFileListModel");
    qmlRegisterType<tv::gui::TransferModel>("TeleVault", 1, 0, "TransferModel");
    qmlRegisterSingletonType(QUrl("qrc:/qml/Theme.qml"), "TeleVault", 1, 0, "Theme");

    tv::gui::CliBridge bridge;

    QQmlApplicationEngine engine;
    engine.addImportPath("qrc:/");
    engine.addImportPath("qrc:/qml");
    engine.rootContext()->setContextProperty("bridge", &bridge);
    engine.rootContext()->setContextProperty("fileModel", bridge.fileModel());
    engine.rootContext()->setContextProperty("transferModel", bridge.transferModel());

    const QUrl url(QStringLiteral("qrc:/qml/Main.qml"));
    QObject::connect(
        &engine,
        &QQmlApplicationEngine::objectCreated,
        &app,
        [url](QObject* obj, const QUrl& objUrl) {
            if (!obj && url == objUrl) {
                QCoreApplication::exit(-1);
            }
        },
        Qt::QueuedConnection);

    engine.load(url);

    // Initial data load
    bridge.refreshAll();

    return app.exec();
}
