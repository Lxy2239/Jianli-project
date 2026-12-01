#include "Models.h"

#include <QBrush>
#include <QDateTime>
#include <QFont>

// ---------------------------------------------------------------- 颜色映射

QColor verdictColor(const QString& verdict)
{
    if (verdict == QLatin1String("PASS") || verdict == QLatin1String("OK"))
        return QColor(0x2e, 0x7d, 0x32);
    if (verdict == QLatin1String("FAIL") || verdict == QLatin1String("NG"))
        return QColor(0xc6, 0x28, 0x28);
    if (verdict == QLatin1String("ERROR"))
        return QColor(0xef, 0x6c, 0x00);
    if (verdict == QLatin1String("SKIP"))
        return QColor(0x75, 0x75, 0x75);
    if (verdict == QLatin1String("RUNNING"))
        return QColor(0x15, 0x65, 0xc0);
    return QColor(0x33, 0x33, 0x33);
}

// ------------------------------------------------------------ RunTableModel

RunTableModel::RunTableModel(QObject* parent)
    : QAbstractTableModel(parent)
{
}

int RunTableModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

int RunTableModel::columnCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant RunTableModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};

    const RunRow& row = m_rows.at(index.row());

    if (role == Qt::DisplayRole) {
        switch (index.column()) {
        case ColSeq:     return row.seq;
        case ColItem:    return row.itemId;
        case ColName:    return row.displayName;
        case ColVerdict: return row.verdict;
        case ColElapsed: return row.elapsedMs;
        case ColMessage: return row.message;
        default:         return {};
        }
    }

    if (role == Qt::ForegroundRole && index.column() == ColVerdict) {
        if (row.verdict == QLatin1String("FAIL") || row.verdict == QLatin1String("ERROR"))
            return QBrush(verdictColor(row.verdict));
    }

    if (role == Qt::FontRole && index.column() == ColVerdict) {
        QFont font;
        font.setBold(true);
        return font;
    }

    if (role == Qt::TextAlignmentRole) {
        if (index.column() == ColSeq || index.column() == ColElapsed)
            return int(Qt::AlignRight | Qt::AlignVCenter);
        if (index.column() == ColVerdict)
            return int(Qt::AlignCenter);
    }

    return {};
}

QVariant RunTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (role != Qt::DisplayRole || orientation != Qt::Horizontal)
        return {};

    switch (section) {
    case ColSeq:     return QStringLiteral("#");
    case ColItem:    return QStringLiteral("测试项");
    case ColName:    return QStringLiteral("名称");
    case ColVerdict: return QStringLiteral("结果");
    case ColElapsed: return QStringLiteral("耗时(ms)");
    case ColMessage: return QStringLiteral("说明");
    default:         return {};
    }
}

void RunTableModel::clear()
{
    beginResetModel();
    m_rows.clear();
    endResetModel();
}

void RunTableModel::beginItem(int seq, const QString& itemId, const QString& displayName)
{
    RunRow row;
    row.seq = seq + 1;   // 引擎是 0 基，人看 1 基
    row.itemId = itemId;
    row.displayName = displayName;
    row.verdict = QStringLiteral("RUNNING");

    const int pos = int(m_rows.size());
    beginInsertRows(QModelIndex(), pos, pos);
    m_rows.append(row);
    endInsertRows();
}

void RunTableModel::endItem(int seq, const core::TestResult& result)
{
    const int pos = seq;
    if (pos < 0 || pos >= m_rows.size())
        return;

    RunRow& row = m_rows[pos];
    row.verdict = core::verdictToString(result.verdict);
    row.elapsedMs = result.elapsedMs;
    row.message = result.message;
    if (row.itemId.isEmpty())
        row.itemId = result.itemId;

    emit dataChanged(index(pos, 0), index(pos, ColumnCount - 1));
}

void RunTableModel::markCancelledRemaining(int fromSeq, const QList<QString>& itemIds)
{
    for (int i = fromSeq; i < itemIds.size(); ++i) {
        RunRow row;
        row.seq = i + 1;
        row.itemId = itemIds.at(i);
        row.verdict = QStringLiteral("SKIP");
        row.message = QStringLiteral("已取消");

        const int pos = int(m_rows.size());
        beginInsertRows(QModelIndex(), pos, pos);
        m_rows.append(row);
        endInsertRows();
    }
}

int RunTableModel::passCount() const
{
    int n = 0;
    for (const RunRow& r : m_rows)
        if (r.verdict == QLatin1String("PASS"))
            ++n;
    return n;
}

int RunTableModel::failCount() const
{
    int n = 0;
    for (const RunRow& r : m_rows)
        if (r.verdict == QLatin1String("FAIL") || r.verdict == QLatin1String("ERROR"))
            ++n;
    return n;
}

// -------------------------------------------------------- HistoryTableModel

HistoryTableModel::HistoryTableModel(QObject* parent)
    : QAbstractTableModel(parent)
{
}

int HistoryTableModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : int(m_records.size());
}

int HistoryTableModel::columnCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant HistoryTableModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= m_records.size())
        return {};

    const core::RunRecord& r = m_records.at(index.row());

    if (role == Qt::DisplayRole) {
        switch (index.column()) {
        case ColTime:
            return QDateTime::fromMSecsSinceEpoch(r.finishedAtMs)
                .toString(QStringLiteral("MM-dd HH:mm:ss"));
        case ColUnit:    return r.unitId;
        case ColPlan:    return QStringLiteral("%1@%2").arg(r.planId, r.planVersion);
        case ColVerdict: return r.verdict;
        case ColTotal:   return r.total;
        case ColFailed:  return r.failed;
        default:         return {};
        }
    }

    if (role == Qt::ForegroundRole && index.column() == ColVerdict)
        return QBrush(verdictColor(r.verdict));

    if (role == Qt::TextAlignmentRole) {
        if (index.column() == ColTotal || index.column() == ColFailed)
            return int(Qt::AlignRight | Qt::AlignVCenter);
        if (index.column() == ColVerdict)
            return int(Qt::AlignCenter);
    }

    return {};
}

QVariant HistoryTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (role != Qt::DisplayRole || orientation != Qt::Horizontal)
        return {};

    switch (section) {
    case ColTime:    return QStringLiteral("时间");
    case ColUnit:    return QStringLiteral("序列号");
    case ColPlan:    return QStringLiteral("计划");
    case ColVerdict: return QStringLiteral("结果");
    case ColTotal:   return QStringLiteral("项数");
    case ColFailed:  return QStringLiteral("失败");
    default:         return {};
    }
}

void HistoryTableModel::setRecords(const QList<core::RunRecord>& records)
{
    beginResetModel();
    m_records = records;
    endResetModel();
}

qint64 HistoryTableModel::runIdAt(int row) const
{
    if (row < 0 || row >= m_records.size())
        return -1;
    return m_records.at(row).id;
}
