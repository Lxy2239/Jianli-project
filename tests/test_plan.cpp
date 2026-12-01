// 11.3.3 test_plan：配置解析与校验（9 个用例）
//
// 这一组最便宜也最值钱：配置是产线最容易出错的地方，而且它完全不需要
// 设备、插件、数据库——只喂 JSON 字符串，断言"字段真的被解析进来了"。
//
// 用 QTEST_GUILESS_MAIN：需要 QCoreApplication（QDir/QFile 的路径行为），
// 但不需要 GUI。

#include <QtTest>

#include <QDir>
#include <QFileInfo>
#include <QString>

#include "TestSupport.h"

#include "core/Types.h"
#include "core/TestPlan.h"

using core::TestPlan;
using core::TestPlanLoader;

namespace {

// 一份最小可用的测试计划：一台仿真设备 + 一个电压测试项。
QByteArray minimalPlan()
{
    return R"({
        "planId": "LINE-A",
        "version": "1.0.0",
        "devices": [
            { "name": "dmm", "driver": "sim", "params": { "values": { "MEAS:VOLT? DC": 5.0 } } }
        ],
        "items": [
            { "id": "v5", "plugin": "voltage", "timeoutMs": 1000,
              "params": { "channel": "dmm", "tolLow": 4.75, "tolHigh": 5.25 } }
        ]
    })";
}

} // namespace

class TestPlanTest : public QObject
{
    Q_OBJECT

private slots:
    void loadsValidPlan();
    void rejectsZeroTimeout();
    void rejectsBrokenJson();
    void rejectsMissingPlanId();
    void rejectsEmptyItems();
    void rejectsDuplicateItemIds();
    void rejectsDuplicateDeviceNames();
    void resolvesRelativeTracePath();
    void roundTripPreservesData();
};

// 每个断言都对应一个"字段真的被解析进来了"。
void TestPlanTest::loadsValidPlan()
{
    TestPlan plan;
    QString error;
    QVERIFY2(TestPlanLoader::loadFromJson(minimalPlan(), &plan, &error), qPrintable(error));

    QCOMPARE(plan.planId, QStringLiteral("LINE-A"));
    QCOMPARE(plan.version, QStringLiteral("1.0.0"));
    QCOMPARE(plan.devices.size(), 1);
    QCOMPARE(plan.items.size(), 1);
    QCOMPARE(plan.items.first().plugin, QStringLiteral("voltage"));
    QCOMPARE(plan.items.first().timeoutMs, 1000);
    QCOMPARE(plan.items.first().params.value(QStringLiteral("channel")).toString(),
             QStringLiteral("dmm"));
    QVERIFY(plan.isValid());
}

// 错误路径每个用例只做一件事：证明"是因为这条校验"而拒绝，
// 所以除了 false 还要查错误文本片段。
void TestPlanTest::rejectsZeroTimeout()
{
    TestPlan plan;
    QString error;
    QVERIFY(!TestPlanLoader::loadFromJson(
        R"({"planId":"X","items":[{"id":"a","plugin":"voltage","timeoutMs":0}]})",
        &plan, &error));
    QVERIFY(error.contains(QStringLiteral("timeoutMs")));
}

void TestPlanTest::rejectsBrokenJson()
{
    TestPlan plan;
    QString error;
    QVERIFY(!TestPlanLoader::loadFromJson("{ not json", &plan, &error));
    QVERIFY(error.contains(QStringLiteral("JSON")));
}

void TestPlanTest::rejectsMissingPlanId()
{
    TestPlan plan;
    QString error;
    QVERIFY(!TestPlanLoader::loadFromJson(
        R"({"items":[{"id":"a","plugin":"voltage","timeoutMs":1000}]})", &plan, &error));
    QVERIFY(error.contains(QStringLiteral("planId")));
}

void TestPlanTest::rejectsEmptyItems()
{
    TestPlan plan;
    QString error;
    QVERIFY(!TestPlanLoader::loadFromJson(R"({"planId":"X","items":[]})", &plan, &error));
    QVERIFY(error.contains(QStringLiteral("至少")));
}

void TestPlanTest::rejectsDuplicateItemIds()
{
    TestPlan plan;
    QString error;
    QVERIFY(!TestPlanLoader::loadFromJson(
        R"({"planId":"X","items":[
            {"id":"a","plugin":"voltage","timeoutMs":1000},
            {"id":"a","plugin":"voltage","timeoutMs":1000}]})",
        &plan, &error));
    QVERIFY(error.contains(QStringLiteral("重复")));
}

void TestPlanTest::rejectsDuplicateDeviceNames()
{
    TestPlan plan;
    QString error;
    QVERIFY(!TestPlanLoader::loadFromJson(
        R"({"planId":"X",
            "devices":[{"name":"d","driver":"sim"},{"name":"d","driver":"sim"}],
            "items":[{"id":"a","plugin":"voltage","timeoutMs":1000}]})",
        &plan, &error));
    QVERIFY(error.contains(QStringLiteral("重复")));
}

// 计划文件里写的是相对路径，运行时工作目录却是别处 —— 解析期就钉成绝对路径，
// 是唯一靠谱的地方，否则现场回放会找不到 trace。
void TestPlanTest::resolvesRelativeTracePath()
{
    const QString base = QDir::tempPath();
    const QByteArray json = R"({
        "planId": "TRACE",
        "devices": [
            { "name": "rec", "driver": "replay", "params": { "file": "traces/a.ptlog" } }
        ],
        "items": [
            { "id": "v5", "plugin": "voltage", "timeoutMs": 1000 }
        ]
    })";

    TestPlan plan;
    QString error;
    QVERIFY2(TestPlanLoader::loadFromJson(json, &plan, &error, base), qPrintable(error));

    QCOMPARE(plan.devices.size(), 1);
    const QString expected = QDir(base).absoluteFilePath(QStringLiteral("traces/a.ptlog"));
    QCOMPARE(plan.devices.first().traceFile, expected);
    QVERIFY(QFileInfo(plan.devices.first().traceFile).isAbsolute());
}

// 守"保存能还原"：saveToJson 平时没人用，没有这条用例它就是个没人验证的摆设。
void TestPlanTest::roundTripPreservesData()
{
    TestPlan first;
    QString error;
    QVERIFY2(TestPlanLoader::loadFromJson(minimalPlan(), &first, &error), qPrintable(error));

    const QByteArray saved = TestPlanLoader::saveToJson(first);
    QVERIFY(!saved.isEmpty());

    TestPlan second;
    error.clear();
    QVERIFY2(TestPlanLoader::loadFromJson(saved, &second, &error), qPrintable(error));

    QCOMPARE(second.planId, first.planId);
    QCOMPARE(second.items.size(), first.items.size());
    QCOMPARE(second.items.first().id, first.items.first().id);
    QCOMPARE(second.devices.size(), first.devices.size());
    QCOMPARE(second.devices.first().name, first.devices.first().name);
}

QTEST_GUILESS_MAIN(TestPlanTest)

#include "test_plan.moc"
