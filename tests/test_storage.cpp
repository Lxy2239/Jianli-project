// 存储层测试：入库、追溯查询、分页统计。
// 用临时目录里的真 SQLite，不打桩——SQL 写错（列名、ORDER BY、外键）只有真库能发现。
//
// 每个用例都从"一个空库"开始，跑完立刻 shutdown()：
// 分页/计数断言（countRuns == 5）最怕上一个用例留下的残留行。

#include <QtTest>

#include <QSet>

#include "TestSupport.h"
#include "core/Storage.h"

using namespace core;

class TestStorage : public QObject
{
    Q_OBJECT

private slots:
    // 每个用例前：全新的临时目录 + 全新的库
    void init()
    {
        m_dir = testsupport::freshScratchDir(QStringLiteral("storage"));
        m_dbPath = m_dir + QStringLiteral("/test.db");

        QString error;
        QVERIFY2(Storage::init(m_dbPath, &error), qPrintable(error));
    }

    // 每个用例后：关连接、清 WAL，下一轮才是干净的
    void cleanup()
    {
        Storage::shutdown();
    }

    void saveAndQuery()
    {
        TestPlan plan;
        plan.planId = QStringLiteral("LINE-A");
        plan.version = QStringLiteral("1.2.3");
        plan.operatorName = QStringLiteral("tester");

        ResultRepository repo;
        QString error;
        const qint64 runId = repo.beginRun(plan, QStringLiteral("SN-0001"),
                                           QStringLiteral("1.0.0"), &error);
        QVERIFY2(runId > 0, qPrintable(error));

        TestResult pass = TestResult::makePass(QStringLiteral("voltage_5v"), 42);
        pass.message = QStringLiteral("平均 5.02 V");
        pass.measurements.append(
            Measurement{QStringLiteral("v"), 5.02, QStringLiteral("V"), 1});
        QVERIFY2(repo.appendItem(runId, 0, pass, &error), qPrintable(error));

        TestResult fail = TestResult::makeFail(QStringLiteral("current"), QStringLiteral("超限"), 17);
        QVERIFY2(repo.appendItem(runId, 1, fail, &error), qPrintable(error));

        QVERIFY2(repo.endRun(runId, 2, 1, 1, &error), qPrintable(error));

        // ---- 读回 run：字段顺序（id DESC 那 11 列）写反了这里立刻红 ----
        const QList<RunRecord> runs = repo.queryRuns(QStringLiteral("SN-0001"), 10, 0, &error);
        QCOMPARE(runs.size(), 1);
        const RunRecord& run = runs.first();
        QCOMPARE(run.unitId, QStringLiteral("SN-0001"));
        QCOMPARE(run.planId, QStringLiteral("LINE-A"));
        QCOMPARE(run.planVersion, QStringLiteral("1.2.3"));
        // endRun 的 verdict：failed != 0 时必须落 "FAIL"
        QCOMPARE(run.verdict, QStringLiteral("FAIL"));
        QCOMPARE(run.total, 2);
        QCOMPARE(run.passed, 1);
        QCOMPARE(run.failed, 1);
        QVERIFY2(run.startedAtMs > 0, "started_at 没写进去");
        QVERIFY2(run.finishedAtMs >= run.startedAtMs, "finished_at 应不早于 started_at");

        // ---- 读回 item + measurement：按 seq 排序，测量值原样还原 ----
        const QList<ItemRecord> items = repo.queryItems(runId, &error);
        QCOMPARE(items.size(), 2);
        QCOMPARE(items.at(0).itemId, QStringLiteral("voltage_5v"));
        QCOMPARE(items.at(0).verdict, QStringLiteral("PASS"));
        QCOMPARE(items.at(0).message, QStringLiteral("平均 5.02 V"));
        QCOMPARE(items.at(0).measurements.size(), 1);
        QCOMPARE(items.at(0).measurements.first().key, QStringLiteral("v"));
        QCOMPARE(items.at(0).measurements.first().value, 5.02);
        QCOMPARE(items.at(0).measurements.first().unit, QStringLiteral("V"));
        QCOMPARE(items.at(1).itemId, QStringLiteral("current"));
        QCOMPARE(items.at(1).verdict, QStringLiteral("FAIL"));
        QCOMPARE(items.at(1).message, QStringLiteral("超限"));
        QCOMPARE(items.at(1).measurements.size(), 0);
    }

    void counterAndPaging()
    {
        TestPlan plan;
        plan.planId = QStringLiteral("LINE-B");

        ResultRepository repo;
        QString error;
        for (int i = 0; i < 5; ++i) {
            const QString sn = QStringLiteral("PAGE-%1").arg(i);
            const qint64 id = repo.beginRun(plan, sn, QStringLiteral("1.0.0"), &error);
            QVERIFY2(id > 0, qPrintable(error));
            QVERIFY2(repo.endRun(id, 1, 1, 0, &error), qPrintable(error));
        }

        // LIKE 过滤：只数 PAGE- 这 5 条
        QCOMPARE(repo.countRuns(QStringLiteral("PAGE-"), &error), 5);

        const QList<RunRecord> page1 = repo.queryRuns(QStringLiteral("PAGE-"), 2, 0, &error);
        const QList<RunRecord> page2 = repo.queryRuns(QStringLiteral("PAGE-"), 2, 2, &error);
        QCOMPARE(page1.size(), 2);
        QCOMPARE(page2.size(), 2);

        // 两页不能重复：LIMIT/OFFSET 写反的典型症状就是同一批行反复出现
        QSet<qint64> ids;
        for (const RunRecord& r : page1)
            ids.insert(r.id);
        for (const RunRecord& r : page2)
            ids.insert(r.id);
        QCOMPARE(ids.size(), 4);

        // ORDER BY id DESC：第一页整体比第二页新
        QVERIFY2(page1.first().id > page2.first().id,
                 qPrintable(QStringLiteral("分页顺序不对: page1.first=%1, page2.first=%2")
                                .arg(page1.first().id)
                                .arg(page2.first().id)));

        // 第三页只剩 1 条——总数和分页能对上
        const QList<RunRecord> page3 = repo.queryRuns(QStringLiteral("PAGE-"), 2, 4, &error);
        QCOMPARE(page3.size(), 1);
    }

private:
    QString m_dir;
    QString m_dbPath;
};

QTEST_GUILESS_MAIN(TestStorage)
#include "test_storage.moc"
