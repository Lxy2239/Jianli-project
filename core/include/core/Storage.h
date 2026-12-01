#pragma once

#include <QList>
#include <QString>
#include <QSqlDatabase>

#include "core/Export.h"
#include "core/Types.h"

namespace core {

/// 一次产测 = 一条 run（对应一台产品）
struct RunRecord {
    qint64 id = 0;
    QString unitId;
    QString planId;
    QString planVersion;
    QString operatorName;
    QString verdict;
    qint64 startedAtMs = 0;
    qint64 finishedAtMs = 0;
    int total = 0;
    int passed = 0;
    int failed = 0;
};

struct ItemRecord {
    QString itemId;
    QString verdict;
    QString message;
    qint64 elapsedMs = 0;
    QList<Measurement> measurements;
};

/// 数据库生命周期（建库、建表、关闭）
class PROTEST_CORE_EXPORT Storage
{
public:
    static bool init(const QString& dbPath, QString* error = nullptr);
    static void shutdown();
    static QString databasePath();

    /// 当前线程的数据库连接（按线程 id 惰性创建、自动复用）
    static QSqlDatabase threadConnection();
};

/// 结果仓库：所有 SQL 都收敛在这里。
///
/// 线程安全约定：QSqlDatabase 连接**不能跨线程共享**。
/// 这里按线程 id 惰性创建连接，因此引擎线程、UI 线程、
/// 上报线程各用各的连接，互不干扰。
class PROTEST_CORE_EXPORT ResultRepository
{
public:
    qint64 beginRun(const TestPlan& plan, const QString& unitId, const QString& swVersion,
                    QString* error = nullptr);
    bool appendItem(qint64 runId, int seq, const TestResult& result, QString* error = nullptr);
    bool endRun(qint64 runId, int total, int passed, int failed, QString* error = nullptr);

    int countRuns(const QString& unitFilter = QString(), QString* error = nullptr);
    QList<RunRecord> queryRuns(const QString& unitFilter, int limit, int offset,
                               QString* error = nullptr);
    QList<ItemRecord> queryItems(qint64 runId, QString* error = nullptr);
};

} // namespace core