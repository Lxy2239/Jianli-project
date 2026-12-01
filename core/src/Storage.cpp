#include "core/Storage.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStringList>
#include <QThread>
#include <QVariant>

namespace core {

namespace {

/// 进程内唯一的库路径。init() 写一次，threadConnection() 每建一个连接读一次。
QString g_dbPath;

void setError(QString* error, const QString& message)
{
    if (error)
        *error = message;
}

bool exec(QSqlDatabase& db, const QString& sql, QString* error)
{
    QSqlQuery q(db);
    if (!q.exec(sql)) {
        setError(error, QStringLiteral("SQL 失败: %1 | %2").arg(q.lastError().text(), sql));
        return false;
    }
    return true;
}

/// 建表 SQL 用 raw string，省掉引号转义。
/// 注意：里面不能出现分号字符串常量——init() 是按 ';' 拆开逐条执行的。
QString createSchemaSql()
{
    return QStringLiteral(R"SQL(
CREATE TABLE IF NOT EXISTS run (
    id            INTEGER PRIMARY KEY AUTOINCREMENT,
    unit_id       TEXT    NOT NULL,
    plan_id       TEXT    NOT NULL,
    plan_version  TEXT,
    operator      TEXT,
    sw_version    TEXT,
    verdict       TEXT,
    started_at    INTEGER NOT NULL,
    finished_at   INTEGER,
    total         INTEGER DEFAULT 0,
    passed        INTEGER DEFAULT 0,
    failed        INTEGER DEFAULT 0
);
CREATE INDEX IF NOT EXISTS idx_run_unit    ON run(unit_id);
CREATE INDEX IF NOT EXISTS idx_run_finish  ON run(finished_at DESC);

CREATE TABLE IF NOT EXISTS item_result (
    id          INTEGER PRIMARY KEY AUTOINCREMENT,
    run_id      INTEGER NOT NULL,
    seq         INTEGER NOT NULL,
    item_id     TEXT    NOT NULL,
    plugin      TEXT,
    verdict     TEXT    NOT NULL,
    message     TEXT,
    elapsed_ms  INTEGER DEFAULT 0,
    FOREIGN KEY(run_id) REFERENCES run(id) ON DELETE CASCADE
);
CREATE INDEX IF NOT EXISTS idx_item_run ON item_result(run_id, seq);

CREATE TABLE IF NOT EXISTS measurement (
    id          INTEGER PRIMARY KEY AUTOINCREMENT,
    item_id     INTEGER NOT NULL REFERENCES item_result(id) ON DELETE CASCADE,
    key         TEXT,
    value       REAL,
    unit        TEXT,
    ts_ms       INTEGER
);

CREATE TABLE IF NOT EXISTS uplink (
    id              INTEGER PRIMARY KEY AUTOINCREMENT,
    payload         TEXT    NOT NULL,
    created_at      INTEGER NOT NULL,
    attempts        INTEGER DEFAULT 0,
    next_attempt_at INTEGER DEFAULT 0,
    last_error      TEXT,
    state           TEXT DEFAULT 'pending'
);
CREATE INDEX IF NOT EXISTS idx_uplink_due ON uplink(state, next_attempt_at);
)SQL");
}

/// 连接名带 protest_ 前缀，shutdown() 才能一次性全清。
QString connectionNameForCurrentThread()
{
    return QStringLiteral("protest_%1")
        .arg(quintptr(QThread::currentThreadId()), 0, 16);
}

} // namespace

bool Storage::init(const QString& dbPath, QString* error)
{
    const QFileInfo fi(dbPath);
    QDir dir = fi.absoluteDir();
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        setError(error, QStringLiteral("无法创建数据库目录: %1").arg(dir.absolutePath()));
        return false;
    }

    g_dbPath = fi.absoluteFilePath();

    const QString connName = QStringLiteral("protest_init");
    {
        QSqlDatabase db = QSqlDatabase::contains(connName)
                              ? QSqlDatabase::database(connName)
                              : QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connName);
        db.setDatabaseName(g_dbPath);
        if (!db.open()) {
            setError(error, QStringLiteral("打开数据库失败: %1").arg(db.lastError().text()));
            return false;
        }

        if (!exec(db, QStringLiteral("PRAGMA journal_mode=WAL"), error))
            return false;
        if (!exec(db, QStringLiteral("PRAGMA foreign_keys=ON"), error))
            return false;

        // QSqlQuery::exec() 一次只能跑一条语句，所以按 ';' 拆开逐条执行
        const QStringList statements = createSchemaSql().split(QLatin1Char(';'), Qt::SkipEmptyParts);
        for (const QString& raw : statements) {
            const QString sql = raw.trimmed();
            if (sql.isEmpty())
                continue;
            if (!exec(db, sql, error))
                return false;
        }
    }

    qInfo().noquote() << QStringLiteral("[storage] 数据库就绪: %1").arg(g_dbPath);
    return true;
}

void Storage::shutdown()
{
    const QStringList names = QSqlDatabase::connectionNames();
    for (const QString& name : names) {
        if (!name.startsWith(QLatin1String("protest_")))
            continue;
        {
            // 内层花括号：removeDatabase 之前必须让 QSqlDatabase 变量析构
            QSqlDatabase db = QSqlDatabase::database(name, false);
            if (db.isOpen())
                db.close();
        }
        QSqlDatabase::removeDatabase(name);
    }
}

QString Storage::databasePath()
{
    return g_dbPath;
}

QSqlDatabase Storage::threadConnection()
{
    const QString name = connectionNameForCurrentThread();
    if (QSqlDatabase::contains(name))
        return QSqlDatabase::database(name);

    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
    db.setDatabaseName(g_dbPath);
    db.open();

    // journal_mode=WAL 是库文件里的持久属性，但下面三个都是连接级的，
    // 每个新连接都要单独设一遍。
    QSqlQuery pragma(db);
    pragma.exec(QStringLiteral("PRAGMA journal_mode=WAL"));
    pragma.exec(QStringLiteral("PRAGMA synchronous=NORMAL"));
    pragma.exec(QStringLiteral("PRAGMA busy_timeout=5000"));
    pragma.exec(QStringLiteral("PRAGMA foreign_keys=ON"));
    return db;
}

namespace {

/// Storage::threadConnection() 的短名字，六个仓库方法里都会用到
QSqlDatabase threadDb()
{
    return Storage::threadConnection();
}

} // namespace

qint64 ResultRepository::beginRun(const TestPlan& plan, const QString& unitId,
                                  const QString& swVersion, QString* error)
{
    QSqlDatabase db = threadDb();
    if (!db.isOpen()) {
        setError(error, QStringLiteral("数据库未打开"));
        return -1;
    }

    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "INSERT INTO run(unit_id, plan_id, plan_version, operator, sw_version, started_at) "
        "VALUES(?, ?, ?, ?, ?, ?)"));
    q.addBindValue(unitId);
    q.addBindValue(plan.planId);
    q.addBindValue(plan.version);
    q.addBindValue(plan.operatorName);
    q.addBindValue(swVersion);
    q.addBindValue(QDateTime::currentMSecsSinceEpoch());

    if (!q.exec()) {
        setError(error, QStringLiteral("写入 run 失败: %1").arg(q.lastError().text()));
        return -1;
    }
    return q.lastInsertId().toLongLong();
}

bool ResultRepository::appendItem(qint64 runId, int seq, const TestResult& result, QString* error)
{
    QSqlDatabase db = threadDb();
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "INSERT INTO item_result(run_id, seq, item_id, plugin, verdict, message, elapsed_ms) "
        "VALUES(?, ?, ?, ?, ?, ?, ?)"));
    q.addBindValue(runId);
    q.addBindValue(seq);
    q.addBindValue(result.itemId);
    q.addBindValue(QString());   // plugin：TestResult 里还没有这个字段，先留空
    q.addBindValue(verdictToString(result.verdict));
    q.addBindValue(result.message);
    q.addBindValue(result.elapsedMs);

    if (!q.exec()) {
        setError(error, QStringLiteral("写入 item_result 失败: %1").arg(q.lastError().text()));
        return false;
    }

    const qint64 itemRow = q.lastInsertId().toLongLong();
    for (const Measurement& m : result.measurements) {
        QSqlQuery mq(db);
        mq.prepare(QStringLiteral(
            "INSERT INTO measurement(item_id, key, value, unit, ts_ms) VALUES(?, ?, ?, ?, ?)"));
        mq.addBindValue(itemRow);
        mq.addBindValue(m.key);
        mq.addBindValue(m.value);
        mq.addBindValue(m.unit);
        mq.addBindValue(m.timestampMs);
        if (!mq.exec()) {
            setError(error, QStringLiteral("写入 measurement 失败: %1").arg(mq.lastError().text()));
            return false;
        }
    }
    return true;
}

bool ResultRepository::endRun(qint64 runId, int total, int passed, int failed, QString* error)
{
    QSqlDatabase db = threadDb();
    const QString verdict = (failed == 0 && total > 0) ? QStringLiteral("PASS")
                                                       : QStringLiteral("FAIL");

    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "UPDATE run SET finished_at=?, total=?, passed=?, failed=?, verdict=? WHERE id=?"));
    q.addBindValue(QDateTime::currentMSecsSinceEpoch());
    q.addBindValue(total);
    q.addBindValue(passed);
    q.addBindValue(failed);
    q.addBindValue(verdict);
    q.addBindValue(runId);

    if (!q.exec()) {
        setError(error, QStringLiteral("更新 run 失败: %1").arg(q.lastError().text()));
        return false;
    }
    return true;
}

int ResultRepository::countRuns(const QString& unitFilter, QString* error)
{
    QSqlDatabase db = threadDb();
    QSqlQuery q(db);
    if (unitFilter.isEmpty()) {
        q.prepare(QStringLiteral("SELECT COUNT(*) FROM run"));
    } else {
        q.prepare(QStringLiteral("SELECT COUNT(*) FROM run WHERE unit_id LIKE ?"));
        q.addBindValue(QStringLiteral("%%%1%%").arg(unitFilter));
    }
    if (!q.exec() || !q.next()) {
        setError(error, QStringLiteral("统计 run 失败: %1").arg(q.lastError().text()));
        return 0;
    }
    return q.value(0).toInt();
}

QList<RunRecord> ResultRepository::queryRuns(const QString& unitFilter, int limit, int offset,
                                             QString* error)
{
    QList<RunRecord> rows;
    QSqlDatabase db = threadDb();
    QSqlQuery q(db);

    if (unitFilter.isEmpty()) {
        q.prepare(QStringLiteral(
            "SELECT id, unit_id, plan_id, plan_version, operator, verdict, started_at, "
            "finished_at, total, passed, failed FROM run ORDER BY id DESC LIMIT ? OFFSET ?"));
        q.addBindValue(limit);
        q.addBindValue(offset);
    } else {
        q.prepare(QStringLiteral(
            "SELECT id, unit_id, plan_id, plan_version, operator, verdict, started_at, "
            "finished_at, total, passed, failed FROM run WHERE unit_id LIKE ? "
            "ORDER BY id DESC LIMIT ? OFFSET ?"));
        q.addBindValue(QStringLiteral("%%%1%%").arg(unitFilter));
        q.addBindValue(limit);
        q.addBindValue(offset);
    }

    if (!q.exec()) {
        setError(error, QStringLiteral("查询 run 失败: %1").arg(q.lastError().text()));
        return rows;
    }

    while (q.next()) {
        RunRecord r;
        r.id = q.value(0).toLongLong();
        r.unitId = q.value(1).toString();
        r.planId = q.value(2).toString();
        r.planVersion = q.value(3).toString();
        r.operatorName = q.value(4).toString();
        r.verdict = q.value(5).toString();
        r.startedAtMs = q.value(6).toLongLong();
        r.finishedAtMs = q.value(7).toLongLong();
        r.total = q.value(8).toInt();
        r.passed = q.value(9).toInt();
        r.failed = q.value(10).toInt();
        rows.append(r);
    }
    return rows;
}

QList<ItemRecord> ResultRepository::queryItems(qint64 runId, QString* error)
{
    QList<ItemRecord> rows;
    QSqlDatabase db = threadDb();

    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "SELECT id, item_id, verdict, message, elapsed_ms FROM item_result "
        "WHERE run_id=? ORDER BY seq"));
    q.addBindValue(runId);
    if (!q.exec()) {
        setError(error, QStringLiteral("查询 item_result 失败: %1").arg(q.lastError().text()));
        return rows;
    }

    while (q.next()) {
        ItemRecord r;
        const qint64 itemRow = q.value(0).toLongLong();
        r.itemId = q.value(1).toString();
        r.verdict = q.value(2).toString();
        r.message = q.value(3).toString();
        r.elapsedMs = q.value(4).toLongLong();

        // N+1 查询：明细最多几十项，本机 SQLite 有索引，够用
        QSqlQuery mq(db);
        mq.prepare(QStringLiteral(
            "SELECT key, value, unit, ts_ms FROM measurement WHERE item_id=? ORDER BY id"));
        mq.addBindValue(itemRow);
        if (mq.exec()) {
            while (mq.next()) {
                Measurement m;
                m.key = mq.value(0).toString();
                m.value = mq.value(1).toDouble();
                m.unit = mq.value(2).toString();
                m.timestampMs = mq.value(3).toLongLong();
                r.measurements.append(m);
            }
        }
        rows.append(r);
    }
    return rows;
}

} // namespace core
