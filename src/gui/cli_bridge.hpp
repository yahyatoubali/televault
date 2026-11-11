#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QJsonObject>
#include <QProcess>

#include "file_list_model.hpp"
#include "transfer_model.hpp"

namespace tv::gui {

class CliBridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool authenticated READ isAuthenticated NOTIFY authChanged)
    Q_PROPERTY(QString username READ username NOTIFY authChanged)
    Q_PROPERTY(qint64 userId READ userId NOTIFY authChanged)
    Q_PROPERTY(qint64 channelId READ channelId NOTIFY configChanged)
    Q_PROPERTY(int totalFiles READ totalFiles NOTIFY statsChanged)
    Q_PROPERTY(QString totalSizeFormatted READ totalSizeFormatted NOTIFY statsChanged)
    Q_PROPERTY(qint64 totalSizeBytes READ totalSizeBytes NOTIFY statsChanged)
    Q_PROPERTY(bool isRefreshing READ isRefreshing NOTIFY isRefreshingChanged)
    Q_PROPERTY(QString cliPath READ cliPath WRITE setCliPath NOTIFY cliPathChanged)
    Q_PROPERTY(int chunkSizeMb READ chunkSizeMb NOTIFY configChanged)
    Q_PROPERTY(bool lowResourceMode READ lowResourceMode NOTIFY configChanged)
    Q_PROPERTY(bool encryptionEnabled READ encryptionEnabled NOTIFY configChanged)
    Q_PROPERTY(bool compressionEnabled READ compressionEnabled NOTIFY configChanged)
    Q_PROPERTY(VaultFileListModel* fileModel READ fileModel CONSTANT)
    Q_PROPERTY(TransferModel* transferModel READ transferModel CONSTANT)
    Q_PROPERTY(QVariantList trashList READ trashList NOTIFY trashListChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusMessageChanged)

public:
    explicit CliBridge(QObject* parent = nullptr);

    bool isAuthenticated() const { return m_authenticated; }
    QString username() const { return m_username; }
    qint64 userId() const { return m_userId; }
    qint64 channelId() const { return m_channelId; }
    int totalFiles() const { return m_totalFiles; }
    QString totalSizeFormatted() const { return m_totalSizeFormatted; }
    qint64 totalSizeBytes() const { return m_totalSizeBytes; }
    bool isRefreshing() const { return m_isRefreshing; }
    QString cliPath() const { return m_cliPath; }
    int chunkSizeMb() const { return m_chunkSizeMb; }
    bool lowResourceMode() const { return m_lowResourceMode; }
    bool encryptionEnabled() const { return m_encryptionEnabled; }
    bool compressionEnabled() const { return m_compressionEnabled; }
    VaultFileListModel* fileModel() { return &m_fileModel; }
    TransferModel* transferModel() { return &m_transferModel; }
    QVariantList trashList() const { return m_trashList; }
    QString statusMessage() const { return m_statusMessage; }

    Q_INVOKABLE void refreshAll();
    Q_INVOKABLE void checkAuth();
    Q_INVOKABLE void loadStats();
    Q_INVOKABLE void loadConfig();
    Q_INVOKABLE void saveSettings(qint64 channelId, int chunkSizeMb, bool lowResource, bool encryption, bool compression);

    Q_INVOKABLE void uploadFile(const QString& filePath, const QString& password = "", bool lowResource = false);
    Q_INVOKABLE void uploadDirectory(const QString& dirPath, const QString& password = "", bool lowResource = false);
    Q_INVOKABLE void downloadFile(const QString& name, const QString& destDirectory, const QString& password = "");
    Q_INVOKABLE void deleteFile(const QString& name, bool purge = false);
    Q_INVOKABLE void restoreFile(const QString& name);
    Q_INVOKABLE void emptyTrash();
    Q_INVOKABLE void refreshTrash();
    Q_INVOKABLE void verifyFile(const QString& name);
    Q_INVOKABLE void openFile(const QString& name);
    Q_INVOKABLE void showInFolder(const QString& path);
    Q_INVOKABLE void fetchFileDetails(const QString& name);
    Q_INVOKABLE void generateShareLink(const QString& name, const QString& expires = "1h", const QString& pin = "");
    Q_INVOKABLE void copyToClipboard(const QString& text);
    Q_INVOKABLE void setCliPath(const QString& path);
    Q_INVOKABLE QString formatSize(qint64 bytes) const { return VaultFileListModel::formatSize(bytes); }

signals:
    void authChanged();
    void configChanged();
    void statsChanged();
    void isRefreshingChanged();
    void cliPathChanged();
    void trashListChanged();
    void statusMessageChanged();
    void fileDetailsReceived(const QJsonObject& details);
    void shareLinkGenerated(const QString& link);
    void toastRequested(const QString& text, bool isError = false);

private:
    QString findCliBinary() const;
    void executeAsync(const QStringList& args,
                      std::function<void(int exitCode, const QString& stdoutStr, const QString& stderrStr)> callback);

    bool m_authenticated{false};
    QString m_username;
    qint64 m_userId{0};
    qint64 m_channelId{0};
    int m_totalFiles{0};
    QString m_totalSizeFormatted{"0 B"};
    qint64 m_totalSizeBytes{0};
    bool m_isRefreshing{false};
    QString m_cliPath;
    int m_chunkSizeMb{256};
    bool m_lowResourceMode{false};
    bool m_encryptionEnabled{true};
    bool m_compressionEnabled{true};
    QString m_statusMessage;

    VaultFileListModel m_fileModel;
    TransferModel m_transferModel;
    QVariantList m_trashList;
};

} // namespace tv::gui
