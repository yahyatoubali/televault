#include "file_list_model.hpp"

#include <algorithm>
#include <cmath>
#include <QFileInfo>

namespace tv::gui {

VaultFileListModel::VaultFileListModel(QObject* parent)
    : QAbstractListModel(parent) {}

int VaultFileListModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) return 0;
    return static_cast<int>(m_filteredFiles.size());
}

QVariant VaultFileListModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_filteredFiles.size()) {
        return {};
    }

    const auto& item = m_filteredFiles[index.row()];
    switch (role) {
        case IdRole: return item.id;
        case NameRole: return item.name;
        case SizeRole: return item.size;
        case SizeFormattedRole: return item.sizeFormatted;
        case CategoryRole: return item.category;
        case ExtensionRole: return item.extension;
        case ChunkCountRole: return item.chunkCount;
        case EncryptedRole: return item.isEncrypted;
        case CompressedRole: return item.isCompressed;
        case CreatedRole: return item.createdAt;
        case HashRole: return item.hash;
        default: return {};
    }
}

QHash<int, QByteArray> VaultFileListModel::roleNames() const {
    return {
        {IdRole, "id"},
        {NameRole, "name"},
        {SizeRole, "size"},
        {SizeFormattedRole, "sizeFormatted"},
        {CategoryRole, "category"},
        {ExtensionRole, "extension"},
        {ChunkCountRole, "chunkCount"},
        {EncryptedRole, "isEncrypted"},
        {CompressedRole, "isCompressed"},
        {CreatedRole, "createdAt"},
        {HashRole, "hash"}
    };
}

void VaultFileListModel::setAllFiles(const QList<VaultFileItem>& files) {
    m_allFiles = files;
    applyFilterAndSort();
}

void VaultFileListModel::clear() {
    beginResetModel();
    m_allFiles.clear();
    m_filteredFiles.clear();
    endResetModel();
    emit countChanged();
}

void VaultFileListModel::setCategoryFilter(const QString& category) {
    if (m_categoryFilter != category) {
        m_categoryFilter = category;
        emit filterChanged();
        applyFilterAndSort();
    }
}

void VaultFileListModel::setSearchFilter(const QString& query) {
    if (m_searchQuery != query) {
        m_searchQuery = query;
        emit filterChanged();
        applyFilterAndSort();
    }
}

void VaultFileListModel::setSort(const QString& field, bool ascending) {
    if (m_sortField != field || m_sortAscending != ascending) {
        m_sortField = field;
        m_sortAscending = ascending;
        emit sortChanged();
        applyFilterAndSort();
    }
}

QVariantMap VaultFileListModel::get(int index) const {
    if (index < 0 || index >= m_filteredFiles.size()) return {};
    const auto& item = m_filteredFiles[index];
    QVariantMap map;
    map["id"] = item.id;
    map["name"] = item.name;
    map["size"] = item.size;
    map["sizeFormatted"] = item.sizeFormatted;
    map["category"] = item.category;
    map["extension"] = item.extension;
    map["chunkCount"] = item.chunkCount;
    map["isEncrypted"] = item.isEncrypted;
    map["isCompressed"] = item.isCompressed;
    map["createdAt"] = item.createdAt;
    map["hash"] = item.hash;
    return map;
}

void VaultFileListModel::applyFilterAndSort() {
    beginResetModel();
    m_filteredFiles.clear();

    QString query = m_searchQuery.trimmed().toLower();
    QString cat = m_categoryFilter.toLower();

    for (const auto& f : m_allFiles) {
        if (cat != "all" && f.category != cat) {
            continue;
        }
        if (!query.isEmpty() && !f.name.toLower().contains(query)) {
            continue;
        }
        m_filteredFiles.append(f);
    }

    std::sort(m_filteredFiles.begin(), m_filteredFiles.end(),
              [this](const VaultFileItem& a, const VaultFileItem& b) {
        if (m_sortField == "size") {
            return m_sortAscending ? (a.size < b.size) : (a.size > b.size);
        }
        // Default sort by name
        int cmp = a.name.compare(b.name, Qt::CaseInsensitive);
        return m_sortAscending ? (cmp < 0) : (cmp > 0);
    });

    endResetModel();
    emit countChanged();
}

QString VaultFileListModel::categorize(const QString& extension) {
    QString ext = extension.toLower();
    if (ext.startsWith('.')) ext = ext.mid(1);

    static const QStringList videoExts{"mp4", "mkv", "avi", "mov", "wmv", "flv", "webm", "m4v", "ts"};
    static const QStringList audioExts{"mp3", "wav", "flac", "aac", "ogg", "m4a", "opus", "wma"};
    static const QStringList imageExts{"jpg", "jpeg", "png", "gif", "bmp", "webp", "svg", "tiff", "ico"};
    static const QStringList docExts{"pdf", "doc", "docx", "txt", "md", "rtf", "odt", "epub", "csv", "xls", "xlsx", "ppt", "pptx"};
    static const QStringList archiveExts{"zip", "tar", "gz", "bz2", "xz", "7z", "rar", "zst", "tgz"};
    static const QStringList codeExts{"cpp", "c", "h", "hpp", "py", "js", "ts", "rs", "go", "java", "html", "css", "json", "xml", "sh", "yml", "yaml", "toml", "sql"};

    if (videoExts.contains(ext)) return "video";
    if (audioExts.contains(ext)) return "audio";
    if (imageExts.contains(ext)) return "image";
    if (docExts.contains(ext)) return "document";
    if (archiveExts.contains(ext)) return "archive";
    if (codeExts.contains(ext)) return "code";
    return "other";
}

QString VaultFileListModel::formatSize(qint64 bytes) {
    if (bytes < 1024) {
        return QString("%1 B").arg(bytes);
    }
    const char* units[] = {"B", "KB", "MB", "GB", "TB", "PB"};
    int unitIndex = 0;
    double dBytes = static_cast<double>(bytes);
    while (dBytes >= 1024.0 && unitIndex < 5) {
        dBytes /= 1024.0;
        unitIndex++;
    }
    return QString("%1 %2").arg(dBytes, 0, 'f', (dBytes >= 100.0) ? 0 : (dBytes >= 10.0 ? 1 : 2)).arg(units[unitIndex]);
}

} // namespace tv::gui
