#include "transfer_model.hpp"

#include <QUuid>

namespace tv::gui {

TransferModel::TransferModel(QObject* parent)
    : QAbstractListModel(parent) {}

int TransferModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) return 0;
    return static_cast<int>(m_transfers.size());
}

QVariant TransferModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_transfers.size()) {
        return {};
    }

    const auto& item = m_transfers[index.row()];
    switch (role) {
        case IdRole: return item.id;
        case NameRole: return item.name;
        case PathRole: return item.path;
        case TypeRole: return item.type;
        case CurrentBytesRole: return item.currentBytes;
        case TotalBytesRole: return item.totalBytes;
        case ProgressRole: return item.progress;
        case SpeedRole: return item.speed;
        case StatusRole: return item.status;
        case MessageRole: return item.message;
        default: return {};
    }
}

QHash<int, QByteArray> TransferModel::roleNames() const {
    return {
        {IdRole, "id"},
        {NameRole, "name"},
        {PathRole, "path"},
        {TypeRole, "type"},
        {CurrentBytesRole, "currentBytes"},
        {TotalBytesRole, "totalBytes"},
        {ProgressRole, "progress"},
        {SpeedRole, "speed"},
        {StatusRole, "status"},
        {MessageRole, "message"}
    };
}

int TransferModel::activeCount() const {
    int count = 0;
    for (const auto& item : m_transfers) {
        if (item.status == "Active" || item.status == "Queued") {
            count++;
        }
    }
    return count;
}

QString TransferModel::addTransfer(const QString& name, const QString& path, const QString& type, QProcess* process) {
    QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);

    beginInsertRows(QModelIndex(), 0, 0);
    TransferItem item;
    item.id = id;
    item.name = name;
    item.path = path;
    item.type = type;
    item.status = "Active";
    item.progress = 0.0;
    item.process = process;
    m_transfers.prepend(item);
    endInsertRows();

    emit activeCountChanged();
    emit totalCountChanged();
    return id;
}

void TransferModel::updateProgress(const QString& id, qint64 current, qint64 total, const QString& speed, const QString& message) {
    int idx = findIndex(id);
    if (idx < 0) return;

    auto& item = m_transfers[idx];
    item.currentBytes = current;
    item.totalBytes = total;
    if (total > 0) {
        item.progress = std::min(100.0, (static_cast<double>(current) / static_cast<double>(total)) * 100.0);
    }
    if (!speed.isEmpty()) item.speed = speed;
    if (!message.isEmpty()) item.message = message;

    QModelIndex modelIdx = index(idx);
    emit dataChanged(modelIdx, modelIdx, {CurrentBytesRole, TotalBytesRole, ProgressRole, SpeedRole, MessageRole});
}

void TransferModel::setCompleted(const QString& id, bool success, const QString& message) {
    int idx = findIndex(id);
    if (idx < 0) return;

    auto& item = m_transfers[idx];
    item.status = success ? "Completed" : "Failed";
    item.message = message;
    if (success) {
        item.progress = 100.0;
        item.speed.clear();
    }
    item.process = nullptr;

    QModelIndex modelIdx = index(idx);
    emit dataChanged(modelIdx, modelIdx, {StatusRole, MessageRole, ProgressRole, SpeedRole});
    emit activeCountChanged();
    emit transferFinished(id, success, message);
}

void TransferModel::cancelTransfer(const QString& id) {
    int idx = findIndex(id);
    if (idx < 0) return;

    auto& item = m_transfers[idx];
    if (item.process && item.process->state() != QProcess::NotRunning) {
        item.process->terminate();
        item.process->waitForFinished(500);
        if (item.process && item.process->state() != QProcess::NotRunning) {
            item.process->kill();
        }
    }
    item.status = "Cancelled";
    item.message = "Cancelled by user";
    item.process = nullptr;

    QModelIndex modelIdx = index(idx);
    emit dataChanged(modelIdx, modelIdx, {StatusRole, MessageRole});
    emit activeCountChanged();
    emit transferFinished(id, false, "Cancelled by user");
}

void TransferModel::clearCompleted() {
    beginResetModel();
    QList<TransferItem> kept;
    for (const auto& item : m_transfers) {
        if (item.status == "Active" || item.status == "Queued") {
            kept.append(item);
        }
    }
    m_transfers = kept;
    endResetModel();
    emit totalCountChanged();
}

QVariantMap TransferModel::get(int index) const {
    if (index < 0 || index >= m_transfers.size()) return {};
    const auto& item = m_transfers[index];
    QVariantMap map;
    map["id"] = item.id;
    map["name"] = item.name;
    map["path"] = item.path;
    map["type"] = item.type;
    map["currentBytes"] = item.currentBytes;
    map["totalBytes"] = item.totalBytes;
    map["progress"] = item.progress;
    map["speed"] = item.speed;
    map["status"] = item.status;
    map["message"] = item.message;
    return map;
}

int TransferModel::findIndex(const QString& id) const {
    for (int i = 0; i < m_transfers.size(); ++i) {
        if (m_transfers[i].id == id) return i;
    }
    return -1;
}

} // namespace tv::gui
