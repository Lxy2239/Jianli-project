// 端到端集成测试：真实计划文件 + 真实插件 + 真实设备 + 真实引擎 + 真实数据库。
// 这一层不关心 UI，但它是"这套东西真的能跑"的证据。
//
// 用哪几份计划（都在 config/ 下，经 PROTEST_CONFIG_DIR 宏定位）：
//   testplan_all.json      → 仿真设备、无故障注入：3 项全 PASS（正向基线）
//   testplan_fault.json    → 两台仿真设备 faultRate=1.0：3 项全不通过（反向对照）
//   testplan_replay3.json  → 两台设备回放 traces/demo3.ptlog：3 项全 PASS（回放闭环）
//   testplan.json          → 只用来验证"落库可追溯"；它是 1 项 + faultRate:1.0 的断网演练版本，
//                            不参与上面的 3 项断言（别拿它当"全过"计划）。

#include <QtTest>

#include <QDir>
#include <QFileInfo>

#include "TestSupport.h"
#include "core/DeviceManager.h"
#include "core/PluginManager.h"
#include "core/Storage.h"
#include "core/TestEngine.h"
#include "core/TestPlan.h"

using namespace core;

namespace {

QString configPath(const QString& name)
{
    return QDir(QStringLiteral(PROTEST_CONFIG_DIR)).absoluteFilePath(name);
}

struct Outcome {
    bool loaded = false;   ///< 解析失败 vs "解析成功但全 FAIL/ERROR" 必须能区分
    QString error;
    int total = 0;
    int passed = 0;
    int failed = 0;
    QStringList verdicts;  ///< 每项的判定文本，用来分辨 FAIL 与 ERROR
};

Outcome runPlanFile(PluginManager& plugins, const QString& planFile)
{
    Outcome outcome;

    TestPlan plan;
    if (!TestPlanLoader::loadFromFile(planFile, &plan, &outcome.error))
        return outcome;
    outcome.loaded = true;

    // 真设备：sim / replay 都由 DeviceManager 按计划里的 driver 造出来
    DeviceManager devices;
    if (!devices.loadPlan(plan, &outcome.error))
        return outcome;
    if (!devices.openAll(&outcome.error))
        return outcome;

    // 真引擎：同一线程同步跑，直连即可，不需要工作线程
    TestEngine engine;
    engine.setPlan(plan);
    engine.setDeviceManager(&devices);
    engine.setItemProvider(&plugins);
    engine.setUnitId(QStringLiteral("IT-SN-0001"));

    QObject::connect(&engine, &TestEngine::runFinished, &engine,
                     [&](int t, int p, int f, qint64) {
                         outcome.total = t;
                         outcome.passed = p;
                         outcome.failed = f;
                     });
    QObject::connect(&engine, &TestEngine::itemFinished, &engine,
                     [&](int, const TestResult& result) {
                         outcome.verdicts.append(verdictToString(result.verdict));
                     });

    engine.run();
    devices.closeAll();   // 集成测试里真实地"开设备 → 跑 → 关设备"，和主程序行为一致
    return outcome;
}

} // namespace

class TestIntegration : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // QSignalSpy / 跨线程信号都要求元类型已注册（这里虽然直连，但保持一致）
        core::registerMetaTypes();

        const QString scratch = testsupport::freshScratchDir(QStringLiteral("integration"));
        QString error;
        QVERIFY2(Storage::init(scratch + QStringLiteral("/it.db"), &error), qPrintable(error));

        const int count = m_plugins.loadDirectory(QStringLiteral(PROTEST_PLUGIN_DIR));
        QVERIFY2(count == 3,
                 qPrintable(QStringLiteral("插件未按预期加载（%1 个，期望 3 个）：PROTEST_PLUGIN_DIR=%2；"
                                           "先构建 plugin_voltage / plugin_current / plugin_comm")
                                .arg(count)
                                .arg(QStringLiteral(PROTEST_PLUGIN_DIR))));
    }

    void cleanupTestCase()
    {
        Storage::shutdown();
    }

    void configFilesExist()
    {
        // 三份计划 + 轨迹文件。少任何一个，说明 config/ 没跟着代码走。
        const QStringList required{
            QStringLiteral("testplan_all.json"),
            QStringLiteral("testplan_fault.json"),
            QStringLiteral("testplan_replay3.json"),
            QStringLiteral("traces/demo3.ptlog"),
        };
        for (const QString& name : required) {
            const QString path = configPath(name);
            QVERIFY2(QFileInfo::exists(path),
                     qPrintable(QStringLiteral("缺少配置: %1（PROTEST_CONFIG_DIR=%2）")
                                    .arg(path, QStringLiteral(PROTEST_CONFIG_DIR))));
        }
    }

    void simPlanAllPass()
    {
        const QString planFile = configPath(QStringLiteral("testplan_all.json"));
        const Outcome out = runPlanFile(m_plugins, planFile);
        QVERIFY2(out.loaded, qPrintable(QStringLiteral("%1 → %2").arg(planFile, out.error)));
        QCOMPARE(out.total, 3);
        QCOMPARE(out.passed, 3);
        QCOMPARE(out.failed, 0);
        QCOMPARE(out.verdicts.join(QLatin1Char(',')), QStringLiteral("PASS,PASS,PASS"));
    }

    void faultPlanAllFail()
    {
        // 反向对照：两台仿真设备的 faultRate 都是 1.0，每次查询必注入故障。
        // 只测"全通过"的话，一个永远返回 Pass 的假引擎也能全绿。
        const QString planFile = configPath(QStringLiteral("testplan_fault.json"));
        const Outcome out = runPlanFile(m_plugins, planFile);
        QVERIFY2(out.loaded, qPrintable(QStringLiteral("%1 → %2").arg(planFile, out.error)));
        QCOMPARE(out.total, 3);
        QCOMPARE(out.passed, 0);
        QCOMPARE(out.failed, 3);
        // 注意：设备故障是 ERROR（设备层出错），不是 FAIL（产品超差）——
        // 两者都不算通过，但含义不同，所以这里断言的是 ERROR，别写成 FAIL。
        QCOMPARE(out.verdicts.join(QLatin1Char(',')), QStringLiteral("ERROR,ERROR,ERROR"));
    }

    void replayPlanReproducesRecordedRun()
    {
        // 真回放：两台设备都读 config/traces/demo3.ptlog，轨迹里依次是
        // 3 条 MEAS:VOLT? DC（5.02）、1 条 MEAS:CURR?（0.42）、1 组 PING/PING?（PONG），
        // 所以回放出来必须和录制时一样：3 项全 PASS。
        const QString planFile = configPath(QStringLiteral("testplan_replay3.json"));
        const Outcome out = runPlanFile(m_plugins, planFile);
        QVERIFY2(out.loaded, qPrintable(QStringLiteral("%1 → %2").arg(planFile, out.error)));
        QCOMPARE(out.total, 3);
        QCOMPARE(out.passed, 3);
        QCOMPARE(out.failed, 0);
        QCOMPARE(out.verdicts.join(QLatin1Char(',')), QStringLiteral("PASS,PASS,PASS"));
    }

    void runIsPersistedAndTraceable()
    {
        // 落库后按 SN 查回：测量值能追溯到 5.02，说明 measurement 表那条链路是通的
        TestPlan plan;
        QString error;
        QVERIFY2(TestPlanLoader::loadFromFile(configPath(QStringLiteral("testplan_all.json")),
                                             &plan, &error),
                 qPrintable(error));
        QVERIFY2(!plan.planId.isEmpty(), "计划文件缺少 planId");

        const QString sn = QStringLiteral("TRACE-0001");
        ResultRepository repo;
        const qint64 runId = repo.beginRun(plan, sn, QStringLiteral("test"), &error);
        QVERIFY2(runId > 0, qPrintable(error));

        TestResult result = TestResult::makePass(QStringLiteral("voltage_5v"), 25);
        result.message = QStringLiteral("平均 5.02 V");
        result.measurements.append(
            Measurement{QStringLiteral("voltage_avg"), 5.02, QStringLiteral("V"), 1});
        QVERIFY2(repo.appendItem(runId, 0, result, &error), qPrintable(error));
        QVERIFY2(repo.endRun(runId, 1, 1, 0, &error), qPrintable(error));

        QCOMPARE(repo.countRuns(sn, &error), 1);

        const QList<RunRecord> runs = repo.queryRuns(sn, 10, 0, &error);
        QCOMPARE(runs.size(), 1);
        QCOMPARE(runs.first().unitId, sn);
        QCOMPARE(runs.first().planId, QStringLiteral("LINE-A-ALL-PASS"));
        QCOMPARE(runs.first().verdict, QStringLiteral("PASS"));

        const QList<ItemRecord> items = repo.queryItems(runId, &error);
        QCOMPARE(items.size(), 1);
        QCOMPARE(items.first().itemId, QStringLiteral("voltage_5v"));
        QCOMPARE(items.first().measurements.size(), 1);
        QCOMPARE(items.first().measurements.first().value, 5.02);
    }

private:
    PluginManager m_plugins;
};

QTEST_GUILESS_MAIN(TestIntegration)
#include "test_integration.moc"
