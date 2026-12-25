#pragma once

#include <QAbstractListModel>
#include <QList>
#include <QPointer>
#include <QProcess>
#include <QString>
#include <QVariantMap>

namespace tv::gui {

struct TransferItem {
    QString id;
    QString name;
    QString path;
    QString type; // "Upload" or "Download"
    qint64 currentBytes{0};
    qint64 totalBytes{0};
    double progress{0.0}; // 0 - 100
    QString speed;
    QString status; // "Queued", "Active", "Completed", "Failed", "Cancelled"
    QString message;
    QPointer<QProcess> process;
};

class TransferModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int activeCount READ activeCount NOTIFY activeCountChanged)
    Q_PROPERTY(int totalCount READ totalCount NOTIFY totalCountChanged)

public:
    enum TransferRoles {
        IdRole = Qt::UserRole + 1,
        NameRole,
        PathRole,
        TypeRole,
        CurrentBytesRole,
        TotalBytesRole,
        ProgressRole,
        SpeedRole,
        StatusRole,
        MessageRole
    };

    explicit TransferModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    int activeCount() const;
    int totalCount() const { return m_transfers.size(); }

    QString addTransfer(const QString& name, const QString& path, const QString& type, QProcess* process = nullptr);
    void updateProgress(const QString& id, qint64 current, qint64 total, const QString& speed, const QString& message = "");
    void setCompleted(const QString& id, bool success, const QString& message);

    Q_INVOKABLE void cancelTransfer(const QString& id);
    Q_INVOKABLE void clearCompleted();
    Q_INVOKABLE QVariantMap get(int index) const;

signals:
    void activeCountChanged();
    void totalCountChanged();
    void transferFinished(const QString& id, bool success, const QString& message);

private:
    int findIndex(const QString& id) const;

    QList<TransferItem> m_transfers;
};

} // namespace tv::gui
