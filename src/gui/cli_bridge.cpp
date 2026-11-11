#include "cli_bridge.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QClipboard>
#include <QDebug>

namespace tv::gui {

CliBridge::CliBridge(QObject* parent)
    : QObject(parent)
    , m_cliPath(findCliBinary()) {
    loadConfig();
}

QString CliBridge::findCliBinary() const {
    // 1. Check next to the GUI binary
    QString appDir = QCoreApplication::applicationDirPath();
    QString localTvt = appDir + "/tvt";
    if (QFile::exists(localTvt)) return localTvt;
    QString localTelevault = appDir + "/televault";
    if (QFile::exists(localTelevault)) return localTelevault;

    // 2. Check standard local bin
    QString home = QDir::homePath();
    if (QFile::exists(home + "/.local/bin/tvt")) return home + "/.local/bin/tvt";
    if (QFile::exists(home + "/.local/bin/televault")) return home + "/.local/bin/televault";

    // 3. Search PATH
    QString pathTvt = QStandardPaths::findExecutable("tvt");
    if (!pathTvt.isEmpty()) return pathTvt;
    QString pathTelevault = QStandardPaths::findExecutable("televault");
    if (!pathTelevault.isEmpty()) return pathTelevault;

    return "tvt";
}

void CliBridge::setCliPath(const QString& path) {
    if (m_cliPath != path) {
        m_cliPath = path;
        emit cliPathChanged();
    }
}

void CliBridge::executeAsync(const QStringList& args,
                             std::function<void(int exitCode, const QString& stdoutStr, const QString& stderrStr)> callback) {
    auto* process = new QProcess(this);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("TV_PROGRESS", "1");
    process->setProcessEnvironment(env);

    connect(process, &QProcess::finished, this, [process, callback](int exitCode, QProcess::ExitStatus) {
        QString stdoutStr = QString::fromUtf8(process->readAllStandardOutput());
        QString stderrStr = QString::fromUtf8(process->readAllStandardError());
        callback(exitCode, stdoutStr, stderrStr);
        process->deleteLater();
    });

    process->start(m_cliPath, args);
}

void CliBridge::refreshAll() {
    m_isRefreshing = true;
    emit isRefreshingChanged();

    loadConfig();
    checkAuth();
    loadStats();
    refreshTrash();

    // Fetch file list
    executeAsync({"ls", "--json"}, [this](int exitCode, const QString& out, const QString&) {
        m_isRefreshing = false;
        emit isRefreshingChanged();

        if (exitCode != 0) {
            return;
        }

        // Parse JSON output
        int startBracket = out.indexOf('[');
        int endBracket = out.lastIndexOf(']');
        if (startBracket >= 0 && endBracket > startBracket) {
            QString jsonSlice = out.mid(startBracket, endBracket - startBracket + 1);
            QJsonParseError err;
            QJsonDocument doc = QJsonDocument::fromJson(jsonSlice.toUtf8(), &err);
            if (!err.error && doc.isArray()) {
                QJsonArray arr = doc.array();
                QList<VaultFileItem> files;
                files.reserve(arr.size());

                for (const auto& val : arr) {
                    QJsonObject obj = val.toObject();
                    VaultFileItem item;
                    item.id = obj["id"].toString();
                    item.name = obj["name"].toString();
                    item.size = obj["size"].toInteger();
                    item.sizeFormatted = VaultFileListModel::formatSize(item.size);

                    QFileInfo fi(item.name);
                    item.extension = fi.suffix();
                    item.category = VaultFileListModel::categorize(item.extension);
                    item.isEncrypted = true;
                    item.chunkCount = std::max(1, static_cast<int>(std::ceil(static_cast<double>(item.size) / (256.0 * 1024.0 * 1024.0))));
                    files.append(item);
                }
                m_fileModel.setAllFiles(files);
            }
        }
    });
}

void CliBridge::checkAuth() {
    executeAsync({"whoami", "--json"}, [this](int exitCode, const QString& out, const QString&) {
        int braceStart = out.indexOf('{');
        int braceEnd = out.lastIndexOf('}');
        if (braceStart >= 0 && braceEnd > braceStart) {
            QString jsonSlice = out.mid(braceStart, braceEnd - braceStart + 1);
            QJsonDocument doc = QJsonDocument::fromJson(jsonSlice.toUtf8());
            if (doc.isObject()) {
                QJsonObject obj = doc.object();
                m_authenticated = obj["authenticated"].toBool();
                m_username = obj["username"].toString();
                m_userId = obj["id"].toInteger();
                emit authChanged();
                return;
            }
        }

        // Fallback check: if exit code == 0 and contains "User: @"
        if (exitCode == 0 && out.contains("User: @")) {
            m_authenticated = true;
            QRegularExpression re("User: @(\\w+) \\(ID: (\\d+)\\)");
            auto match = re.match(out);
            if (match.hasMatch()) {
                m_username = match.captured(1);
                m_userId = match.captured(2).toLongLong();
            }
        } else {
            m_authenticated = false;
            m_username.clear();
            m_userId = 0;
        }
        emit authChanged();
    });
}

void CliBridge::loadStats() {
    executeAsync({"stat", "--json"}, [this](int exitCode, const QString& out, const QString&) {
        if (exitCode != 0) return;
        int braceStart = out.indexOf('{');
        int braceEnd = out.lastIndexOf('}');
        if (braceStart >= 0 && braceEnd > braceStart) {
            QString jsonSlice = out.mid(braceStart, braceEnd - braceStart + 1);
            QJsonDocument doc = QJsonDocument::fromJson(jsonSlice.toUtf8());
            if (doc.isObject()) {
                QJsonObject obj = doc.object();
                m_totalFiles = obj["files"].toInt();
                m_totalSizeBytes = obj["total_size"].toInteger();
                m_totalSizeFormatted = VaultFileListModel::formatSize(m_totalSizeBytes);
                emit statsChanged();
            }
        }
    });
}

void CliBridge::loadConfig() {
    QString configPath = QDir::homePath() + "/.config/televault/config.json";
    QFile file(configPath);
    if (!file.open(QIODevice::ReadOnly)) return;

    QByteArray data = file.readAll();
    QJsonDocument doc = QJsonDocument::fromJson(data);
    if (!doc.isObject()) return;

    QJsonObject obj = doc.object();
    m_channelId = obj["channel_id"].toInteger();
    qint64 chunkSize = obj["chunk_size"].toInteger();
    if (chunkSize > 0) {
        m_chunkSizeMb = static_cast<int>(chunkSize / (1024 * 1024));
    }
    m_encryptionEnabled = obj.value("encryption").toBool(true);
    m_compressionEnabled = obj.value("compression").toBool(true);

    if (obj.contains("low_resource")) {
        m_lowResourceMode = obj["low_resource"].toObject().value("enabled").toBool();
    } else if (obj.contains("low_resource_mode")) {
        m_lowResourceMode = obj["low_resource_mode"].toBool();
    }

    emit configChanged();
}

void CliBridge::saveSettings(qint64 channelId, int chunkSizeMb, bool lowResource, bool encryption, bool compression) {
    QString configDir = QDir::homePath() + "/.config/televault";
    QDir().mkpath(configDir);
    QString configPath = configDir + "/config.json";

    QJsonObject root;
    QFile readFile(configPath);
    if (readFile.open(QIODevice::ReadOnly)) {
        root = QJsonDocument::fromJson(readFile.readAll()).object();
        readFile.close();
    }

    m_channelId = channelId;
    m_chunkSizeMb = chunkSizeMb;
    m_lowResourceMode = lowResource;
    m_encryptionEnabled = encryption;
    m_compressionEnabled = compression;

    root["channel_id"] = channelId;
    root["chunk_size"] = static_cast<qint64>(chunkSizeMb) * 1024 * 1024;
    root["encryption"] = encryption;
    root["compression"] = compression;
    root["low_resource_mode"] = lowResource;

    QJsonObject lowResObj = root.value("low_resource").toObject();
    lowResObj["enabled"] = lowResource;
    root["low_resource"] = lowResObj;

    QFile writeFile(configPath);
    if (writeFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        writeFile.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        writeFile.close();
        emit configChanged();
        emit toastRequested("Settings saved successfully.");
    } else {
        emit toastRequested("Failed to save settings file.", true);
    }
}

void CliBridge::uploadFile(const QString& filePath, const QString& password, bool lowResource) {
    QFileInfo fi(filePath);
    if (!fi.exists()) {
        emit toastRequested("File does not exist: " + filePath, true);
        return;
    }

    auto* process = new QProcess(this);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("TV_PROGRESS", "1");
    process->setProcessEnvironment(env);

    QString transferId = m_transferModel.addTransfer(fi.fileName(), filePath, "Upload", process);

    QStringList args{"push", filePath};
    if (!password.isEmpty()) {
        args << "-p" << password;
    }
    if (lowResource || m_lowResourceMode) {
        args << "--low-resource";
    }

    connect(process, &QProcess::readyReadStandardOutput, this, [this, process, transferId, fi]() {
        QString text = QString::fromUtf8(process->readAllStandardOutput());
        // Match progress percentage and size e.g. "] 45% 20 MB/50 MB 4.2 MB/s"
        static QRegularExpression progRe(R"((\d+)%\s+([\d.]+\s+[KMGT]?B)/([\d.]+\s+[KMGT]?B)(?:\s+([\d.]+\s+[KMGT]?B/s))?)");
        auto match = progRe.match(text);
        if (match.hasMatch()) {
            int pct = match.captured(1).toInt();
            QString speed = match.captured(4);
            qint64 total = fi.size();
            qint64 current = (total * pct) / 100;
            m_transferModel.updateProgress(transferId, current, total, speed, QString("%1%").arg(pct));
        } else if (text.contains("Uploading")) {
            m_transferModel.updateProgress(transferId, 0, fi.size(), "", text.trimmed());
        }
    });

    connect(process, &QProcess::readyReadStandardError, this, [this, process, transferId]() {
        QString err = QString::fromUtf8(process->readAllStandardError()).trimmed();
        if (!err.isEmpty()) {
            qWarning() << "Upload STDERR:" << err;
        }
    });

    connect(process, &QProcess::finished, this, [this, transferId, fi](int exitCode, QProcess::ExitStatus) {
        bool ok = (exitCode == 0);
        m_transferModel.setCompleted(transferId, ok, ok ? "Upload completed" : "Upload failed");
        if (ok) {
            emit toastRequested(QString("Uploaded: %1").arg(fi.fileName()));
            refreshAll();
        } else {
            emit toastRequested(QString("Failed to upload: %1").arg(fi.fileName()), true);
        }
    });

    process->start(m_cliPath, args);
    emit toastRequested(QString("Started upload: %1").arg(fi.fileName()));
}

void CliBridge::uploadDirectory(const QString& dirPath, const QString& password, bool lowResource) {
    QFileInfo fi(dirPath);
    if (!fi.exists() || !fi.isDir()) {
        emit toastRequested("Directory does not exist: " + dirPath, true);
        return;
    }

    auto* process = new QProcess(this);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("TV_PROGRESS", "1");
    process->setProcessEnvironment(env);

    QString transferId = m_transferModel.addTransfer(fi.fileName() + " (Folder)", dirPath, "Upload", process);

    QStringList args{"push", dirPath, "-r"};
    if (!password.isEmpty()) {
        args << "-p" << password;
    }
    if (lowResource || m_lowResourceMode) {
        args << "--low-resource";
    }

    connect(process, &QProcess::finished, this, [this, transferId, fi](int exitCode, QProcess::ExitStatus) {
        bool ok = (exitCode == 0);
        m_transferModel.setCompleted(transferId, ok, ok ? "Folder upload completed" : "Upload failed");
        if (ok) {
            emit toastRequested(QString("Uploaded folder: %1").arg(fi.fileName()));
            refreshAll();
        } else {
            emit toastRequested(QString("Failed to upload folder: %1").arg(fi.fileName()), true);
        }
    });

    process->start(m_cliPath, args);
    emit toastRequested(QString("Started folder upload: %1").arg(fi.fileName()));
}

void CliBridge::downloadFile(const QString& name, const QString& destDirectory, const QString& password) {
    QString outPath = destDirectory.isEmpty() ? (QDir::homePath() + "/Downloads/" + name)
                                             : (destDirectory + "/" + name);

    auto* process = new QProcess(this);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("TV_PROGRESS", "1");
    process->setProcessEnvironment(env);

    QString transferId = m_transferModel.addTransfer(name, outPath, "Download", process);

    QStringList args{"pull", name, "-o", outPath};
    if (!password.isEmpty()) {
        args << "-p" << password;
    }

    connect(process, &QProcess::readyReadStandardOutput, this, [this, process, transferId]() {
        QString text = QString::fromUtf8(process->readAllStandardOutput());
        static QRegularExpression progRe(R"((\d+)%\s+([\d.]+\s+[KMGT]?B)/([\d.]+\s+[KMGT]?B)(?:\s+([\d.]+\s+[KMGT]?B/s))?)");
        auto match = progRe.match(text);
        if (match.hasMatch()) {
            int pct = match.captured(1).toInt();
            QString speed = match.captured(4);
            m_transferModel.updateProgress(transferId, pct, 100, speed, QString("%1%").arg(pct));
        }
    });

    connect(process, &QProcess::finished, this, [this, transferId, name, outPath](int exitCode, QProcess::ExitStatus) {
        bool ok = (exitCode == 0);
        m_transferModel.setCompleted(transferId, ok, ok ? "Download completed" : "Download failed");
        if (ok) {
            emit toastRequested(QString("Downloaded: %1").arg(name));
        } else {
            emit toastRequested(QString("Download failed: %1").arg(name), true);
        }
    });

    process->start(m_cliPath, args);
    emit toastRequested(QString("Downloading %1...").arg(name));
}

void CliBridge::deleteFile(const QString& name, bool purge) {
    QStringList args{"rm", name};
    if (purge) args << "--purge";

    executeAsync(args, [this, name, purge](int exitCode, const QString& out, const QString&) {
        if (exitCode == 0) {
            emit toastRequested(purge ? QString("Permanently deleted: %1").arg(name)
                                      : QString("Moved to trash: %1").arg(name));
            refreshAll();
        } else {
            emit toastRequested(QString("Failed to delete %1").arg(name), true);
        }
    });
}

void CliBridge::restoreFile(const QString& name) {
    executeAsync({"restore", name}, [this, name](int exitCode, const QString&, const QString&) {
        if (exitCode == 0) {
            emit toastRequested(QString("Restored: %1").arg(name));
            refreshAll();
        } else {
            emit toastRequested(QString("Failed to restore: %1").arg(name), true);
        }
    });
}

void CliBridge::emptyTrash() {
    executeAsync({"trash", "empty"}, [this](int exitCode, const QString&, const QString&) {
        if (exitCode == 0) {
            emit toastRequested("Trash emptied.");
            refreshTrash();
        } else {
            emit toastRequested("Failed to empty trash.", true);
        }
    });
}

void CliBridge::refreshTrash() {
    executeAsync({"trash", "list", "--json"}, [this](int exitCode, const QString& out, const QString&) {
        if (exitCode != 0) return;
        int bracketStart = out.indexOf('[');
        int bracketEnd = out.lastIndexOf(']');
        if (bracketStart >= 0 && bracketEnd > bracketStart) {
            QString jsonSlice = out.mid(bracketStart, bracketEnd - bracketStart + 1);
            QJsonDocument doc = QJsonDocument::fromJson(jsonSlice.toUtf8());
            if (doc.isArray()) {
                QVariantList list;
                for (const auto& item : doc.array()) {
                    QJsonObject obj = item.toObject();
                    QVariantMap m;
                    m["name"] = obj["name"].toString();
                    qint64 size = obj["size"].toInteger();
                    m["size"] = size;
                    m["sizeFormatted"] = VaultFileListModel::formatSize(size);
                    m["createdAt"] = obj["created_at"].toString();
                    m["version"] = obj["version"].toInt();
                    list.append(m);
                }
                m_trashList = list;
                emit trashListChanged();
            }
        }
    });
}

void CliBridge::verifyFile(const QString& name) {
    executeAsync({"verify", name}, [this, name](int exitCode, const QString& out, const QString&) {
        if (exitCode == 0) {
            emit toastRequested(QString("✓ Integrity verified: %1").arg(name));
        } else {
            emit toastRequested(QString("✗ Verification failed for: %1").arg(name), true);
        }
    });
}

void CliBridge::openFile(const QString& name) {
    QString tempDir = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/televault_preview";
    QDir().mkpath(tempDir);
    QString tempPath = tempDir + "/" + name;

    if (QFile::exists(tempPath)) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(tempPath));
        return;
    }

    emit toastRequested(QString("Downloading %1 for preview...").arg(name));
    executeAsync({"pull", name, "-o", tempPath}, [this, tempPath, name](int exitCode, const QString&, const QString&) {
        if (exitCode == 0 && QFile::exists(tempPath)) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(tempPath));
        } else {
            emit toastRequested(QString("Could not open %1").arg(name), true);
        }
    });
}

void CliBridge::showInFolder(const QString& path) {
    QFileInfo fi(path);
    if (fi.exists()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(fi.absolutePath()));
    }
}

void CliBridge::fetchFileDetails(const QString& name) {
    executeAsync({"info", name, "--json"}, [this](int exitCode, const QString& out, const QString&) {
        if (exitCode != 0) return;
        int braceStart = out.indexOf('{');
        int braceEnd = out.lastIndexOf('}');
        if (braceStart >= 0 && braceEnd > braceStart) {
            QString jsonSlice = out.mid(braceStart, braceEnd - braceStart + 1);
            QJsonDocument doc = QJsonDocument::fromJson(jsonSlice.toUtf8());
            if (doc.isObject()) {
                emit fileDetailsReceived(doc.object());
            }
        }
    });
}

void CliBridge::generateShareLink(const QString& name, const QString& expires, const QString& pin) {
    QStringList args{"share", name, "--expires", expires};
    if (!pin.isEmpty()) {
        args << "--pin" << pin;
    }
    // Share starts a background server or prints the link
    executeAsync(args, [this](int, const QString& out, const QString&) {
        static QRegularExpression urlRe(R"((http://[^\s]+))");
        auto match = urlRe.match(out);
        if (match.hasMatch()) {
            QString url = match.captured(1);
            emit shareLinkGenerated(url);
            emit toastRequested("Share link copied to clipboard: " + url);
            copyToClipboard(url);
        }
    });
}

void CliBridge::copyToClipboard(const QString& text) {
    if (auto* cb = QGuiApplication::clipboard()) {
        cb->setText(text);
        emit toastRequested("Copied to clipboard.");
    }
}

} // namespace tv::gui
