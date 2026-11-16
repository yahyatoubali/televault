#pragma once

#include <QAbstractListModel>
#include <QList>
#include <QString>
#include <QVariantMap>

namespace tv::gui {

struct VaultFileItem {
    QString id;
    QString name;
    qint64 size{0};
    QString sizeFormatted;
    QString category;
    QString extension;
    int chunkCount{0};
    bool isEncrypted{true};
    bool isCompressed{false};
    QString createdAt;
    QString hash;
};

class VaultFileListModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(QString categoryFilter READ categoryFilter WRITE setCategoryFilter NOTIFY filterChanged)
    Q_PROPERTY(QString searchQuery READ searchQuery WRITE setSearchQuery NOTIFY filterChanged)
    Q_PROPERTY(QString sortField READ sortField WRITE setSortField NOTIFY sortChanged)
    Q_PROPERTY(bool sortAscending READ sortAscending WRITE setSortAscending NOTIFY sortChanged)

public:
    enum FileRoles {
        IdRole = Qt::UserRole + 1,
        NameRole,
        SizeRole,
        SizeFormattedRole,
        CategoryRole,
        ExtensionRole,
        ChunkCountRole,
        EncryptedRole,
        CompressedRole,
        CreatedRole,
        HashRole
    };

    explicit VaultFileListModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return m_filteredFiles.size(); }
    QString categoryFilter() const { return m_categoryFilter; }
    QString searchQuery() const { return m_searchQuery; }
    QString sortField() const { return m_sortField; }
    bool sortAscending() const { return m_sortAscending; }

    void setSearchQuery(const QString& query) { setSearchFilter(query); }
    void setSortField(const QString& field) { setSort(field, m_sortAscending); }
    void setSortAscending(bool ascending) { setSort(m_sortField, ascending); }

    void setAllFiles(const QList<VaultFileItem>& files);
    void clear();

    Q_INVOKABLE void setCategoryFilter(const QString& category);
    Q_INVOKABLE void setSearchFilter(const QString& query);
    Q_INVOKABLE void setSort(const QString& field, bool ascending);
    Q_INVOKABLE QVariantMap get(int index) const;

    static QString categorize(const QString& extension);
    static QString formatSize(qint64 bytes);

signals:
    void countChanged();
    void filterChanged();
    void sortChanged();

private:
    void applyFilterAndSort();

    QList<VaultFileItem> m_allFiles;
    QList<VaultFileItem> m_filteredFiles;

    QString m_categoryFilter{"all"};
    QString m_searchQuery;
    QString m_sortField{"name"};
    bool m_sortAscending{true};
};

} // namespace tv::gui
