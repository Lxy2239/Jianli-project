#pragma once

#include <QAbstractTableModel>
#include <QColor>
#include <QList>

#include "core/Storage.h"
#include "core/Types.h"

/// 当前一轮测试的每一行
struct RunRow {
    int seq = 0;
    QString itemId;
    QString displayName;
    QString verdict;      ///< PASS / FAIL / ERROR / SKIP / RUNNING
    qint64 elapsedMs = 0;
    QString message;
};

class RunTableModel : public QAbstractTableModel
{
    Q_OBJECT
public:
    enum Column { ColSeq = 0, ColItem, ColName, ColVerdict, ColElapsed, ColMessage, ColumnCount };

    explicit RunTableModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;

    void clear();
    void beginItem(int seq, const QString& itemId, const QString& displayName);
    void endItem(int seq, const core::TestResult& result);
    void markCancelledRemaining(int fromSeq, const QList<QString>& itemIds);

    int passCount() const;
    int failCount() const;

private:
    QList<RunRow> m_rows;
};

class HistoryTableModel : public QAbstractTableModel
{
    Q_OBJECT
public:
    enum Column { ColTime = 0, ColUnit, ColPlan, ColVerdict, ColTotal, ColFailed, ColumnCount };

    explicit HistoryTableModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;

    void setRecords(const QList<core::RunRecord>& records);
    qint64 runIdAt(int row) const;

private:
    QList<core::RunRecord> m_records;
};

/// 快捷创建"结果色"的样式串，表格和标签共用
QColor verdictColor(const QString& verdict);