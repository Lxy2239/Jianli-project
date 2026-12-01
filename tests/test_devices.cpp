// 11.3.4 test_devices：仿真 / 录制 / 回放（9 个用例）
//
// 这一组是"仿真/回放"那条能力的验收证据：
//   - 录制→回放闭环（值与顺序都必须一致，请求恰好消费完）
//   - 故障注入可重复（faultRate=1.0 一定出错；不注入时连跑 20 次都不许错）
//   - 超时与取消真的生效（宽松阈值，抓"完全没生效"而不是抓几十毫秒抖动）
//
// 用 QTEST_GUILESS_MAIN：需要 QCoreApplication/QTimer/QElapsedTimer 的时序行为，
// 但不需要 GUI。

#include <QtTest>

#include <QElapsedTimer>
#include <QString>
#include <QVariant>
#include <QVariantMap>

#include <atomic>
#include <memory>
#include <utility>

#include "TestSupport.h"

#include "core/IDevice.h"
#include "core/RecordingDevice.h"
#include "core/ReplayDevice.h"
#include "core/SimulatedDevice.h"
#include "core/Types.h"

using core::RecordingDevice;
using core::ReplayDevice;
using core::SimulatedDevice;

namespace {

/// 造一台"只认 MEAS:VOLT? DC / MEAS:CURR?"的仿真表。
std::unique_ptr<SimulatedDevice> makeSimDevice()
{
    return std::make_unique<SimulatedDevice>(
        QStringLiteral("dmm"),
        QVariantMap{{QStringLiteral("values"),
                     QVariantMap{{QStringLiteral("MEAS:VOLT? DC"), 5.12},
                                 {QStringLiteral("MEAS:CURR?"), 0.42}}}});
}

QString tracePath(const QString& dir, const QString& fileName)
{
    return dir + QLatin1Char('/') + fileName;
}

} // namespace

class DevicesTest : public QObject
{
    Q_OBJECT

private slots:
    void recordThenReplayRoundTrip();
    void simFaultInjectionIsDeterministic();
    void simReturnsConfiguredValue();
    void simPrefixMatchesCommand();
    void simRejectsUnknownCommand();
    void simRespectsTimeout();
    void simHonorsCancelFlag();
    void replayStrictModeRejectsWrongOrder();
    void replayExhaustedReportsError();
};

// 整个项目最有说服力的一条测试：录下来的现场能被原样放出来。
void DevicesTest::recordThenReplayRoundTrip()
{
    const QString dir = testsupport::freshScratchDir(QStringLiteral("devices-record-replay"));
    const QString traceFile = tracePath(dir, QStringLiteral("run.ptlog"));

    // 1) 录：用仿真设备当"真机"，外面包一层 RecordingDevice。
    //    大括号是为了让录制对象先析构、trace 句柄先关，再打开回放；
    //    顺序错了会读到半截文件。
    {
        RecordingDevice rec(makeSimDevice(), traceFile);
        QString error;
        QVERIFY2(rec.open(&error), qPrintable(error));
        QCOMPARE(rec.query(QStringLiteral("MEAS:VOLT? DC"), 1000, &error).toDouble(), 5.12);
        QCOMPARE(rec.query(QStringLiteral("MEAS:CURR?"), 1000, &error).toDouble(), 0.42);
        rec.close();
    }

    // 2) 放：同一个轨迹重放，值与顺序都必须一致。
    {
        ReplayDevice replay(QStringLiteral("dmm"), traceFile, true);
        QString error;
        QVERIFY2(replay.open(&error), qPrintable(error));
        QCOMPARE(replay.query(QStringLiteral("MEAS:VOLT? DC"), 1000, &error).toDouble(), 5.12);
        QCOMPARE(replay.query(QStringLiteral("MEAS:CURR?"), 1000, &error).toDouble(), 0.42);
        // 请求被"恰好"消费完：多了说明有重复，少了说明漏读。
        QCOMPARE(replay.remainingRequests(), 0);
        replay.close();
    }
}

// faultRate=1.0 一定出错，比"概率 0.3 碰运气"可靠一万倍；
// 后半段是反向对照：不注入故障时连跑 20 次都不许错。
void DevicesTest::simFaultInjectionIsDeterministic()
{
    const QVariantMap params{
        {QStringLiteral("values"), QVariantMap{{QStringLiteral("MEAS:VOLT? DC"), 5.0}}},
        {QStringLiteral("faultRate"), 1.0},
        {QStringLiteral("seed"), 7}};

    SimulatedDevice dev(QStringLiteral("dmm"), params);
    QString error;
    QVERIFY(dev.open(&error));
    dev.query(QStringLiteral("MEAS:VOLT? DC"), 1000, &error);
    QVERIFY(error.contains(QStringLiteral("故障")));
    dev.close();

    SimulatedDevice good(QStringLiteral("dmm"),
                         {{QStringLiteral("values"),
                           QVariantMap{{QStringLiteral("MEAS:VOLT? DC"), 5.0}}}});
    QVERIFY(good.open(&error));
    for (int i = 0; i < 20; ++i) {
        // error.clear() 每次都要：否则第 1 次的错误会留到第 2 次，必然误报。
        error.clear();
        QCOMPARE(good.query(QStringLiteral("MEAS:VOLT? DC"), 1000, &error).toDouble(), 5.0);
        QVERIFY(error.isEmpty());
    }
    good.close();
}

void DevicesTest::simReturnsConfiguredValue()
{
    SimulatedDevice dev(QStringLiteral("dmm"),
                        QVariantMap{{QStringLiteral("values"),
                                     QVariantMap{{QStringLiteral("MEAS:VOLT? DC"), 5.02}}}});
    QString error;
    QVERIFY2(dev.open(&error), qPrintable(error));

    const QVariant value = dev.query(QStringLiteral("MEAS:VOLT? DC"), 1000, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(value.toDouble(), 5.02);
    dev.close();
}

// 真机的 SCPI 常带后缀：配置 "MEAS:VOLT?"，查询 "MEAS:VOLT? DC" 也必须命中。
void DevicesTest::simPrefixMatchesCommand()
{
    SimulatedDevice dev(QStringLiteral("dmm"),
                        QVariantMap{{QStringLiteral("values"),
                                     QVariantMap{{QStringLiteral("MEAS:VOLT?"), 3.3}}}});
    QString error;
    QVERIFY2(dev.open(&error), qPrintable(error));

    const QVariant value = dev.query(QStringLiteral("MEAS:VOLT? DC"), 1000, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(value.toDouble(), 3.3);
    dev.close();
}

// 未配置的命令必须报"不认识"。静默返回 0 会让超差检测形同虚设。
void DevicesTest::simRejectsUnknownCommand()
{
    SimulatedDevice dev(QStringLiteral("dmm"),
                        QVariantMap{{QStringLiteral("values"),
                                     QVariantMap{{QStringLiteral("MEAS:VOLT? DC"), 5.0}}}});
    QString error;
    QVERIFY2(dev.open(&error), qPrintable(error));

    const QVariant value = dev.query(QStringLiteral("MEAS:TEMP?"), 1000, &error);
    QVERIFY(!value.isValid());
    QVERIFY2(error.contains(QStringLiteral("不认识")), qPrintable(error));
    dev.close();
}

// baseDelayMs=500 > timeoutMs=50：必须 50ms 级就返回并报超时。
// 断言"远小于 500"而不是"精确等于 50"，是让用例既不误报、又真能抓到"超时没生效"。
void DevicesTest::simRespectsTimeout()
{
    SimulatedDevice dev(QStringLiteral("dmm"),
                        QVariantMap{{QStringLiteral("values"),
                                     QVariantMap{{QStringLiteral("MEAS:VOLT? DC"), 5.0}}},
                                    {QStringLiteral("baseDelayMs"), 500}});
    QString error;
    QVERIFY2(dev.open(&error), qPrintable(error));

    QElapsedTimer timer;
    timer.start();
    const QVariant value = dev.query(QStringLiteral("MEAS:VOLT? DC"), 50, &error);
    const qint64 elapsedMs = timer.elapsed();

    QVERIFY(!value.isValid());
    QVERIFY2(error.contains(QStringLiteral("超时")), qPrintable(error));
    QVERIFY2(elapsedMs < 400, qPrintable(QStringLiteral("耗时 %1ms，超时没有生效").arg(elapsedMs)));
    dev.close();
}

// 取消标志置位后，5 秒的阻塞查询要在 10ms 切片内被拉出来。
void DevicesTest::simHonorsCancelFlag()
{
    SimulatedDevice dev(QStringLiteral("dmm"),
                        QVariantMap{{QStringLiteral("values"),
                                     QVariantMap{{QStringLiteral("MEAS:VOLT? DC"), 5.0}}},
                                    {QStringLiteral("baseDelayMs"), 5000}});
    QString error;
    QVERIFY2(dev.open(&error), qPrintable(error));

    std::atomic_bool cancel{true};
    dev.setCancelFlag(&cancel);

    QElapsedTimer timer;
    timer.start();
    const QVariant value = dev.query(QStringLiteral("MEAS:VOLT? DC"), 5000, &error);
    const qint64 elapsedMs = timer.elapsed();

    QVERIFY(!value.isValid());
    QVERIFY2(error.contains(QStringLiteral("取消")), qPrintable(error));
    QVERIFY2(elapsedMs < 500, qPrintable(QStringLiteral("耗时 %1ms，取消没有生效").arg(elapsedMs)));
    dev.close();
}

// 录的是现场，放错顺序就是误判 —— 严格模式必须报"不匹配"。
void DevicesTest::replayStrictModeRejectsWrongOrder()
{
    const QString dir = testsupport::freshScratchDir(QStringLiteral("devices-replay-strict"));
    const QString traceFile = tracePath(dir, QStringLiteral("order.ptlog"));

    {
        auto inner = std::make_unique<SimulatedDevice>(
            QStringLiteral("dmm"),
            QVariantMap{{QStringLiteral("values"),
                         QVariantMap{{QStringLiteral("A?"), 1.0}, {QStringLiteral("B?"), 2.0}}}});
        RecordingDevice rec(std::move(inner), traceFile);
        QString error;
        QVERIFY2(rec.open(&error), qPrintable(error));
        // 现场顺序：先 A? 后 B?
        QCOMPARE(rec.query(QStringLiteral("A?"), 1000, &error).toDouble(), 1.0);
        QCOMPARE(rec.query(QStringLiteral("B?"), 1000, &error).toDouble(), 2.0);
        rec.close();
    }

    {
        ReplayDevice replay(QStringLiteral("dmm"), traceFile, true);
        QString error;
        QVERIFY2(replay.open(&error), qPrintable(error));

        const QVariant value = replay.query(QStringLiteral("B?"), 1000, &error);
        QVERIFY2(!value.isValid(), "严格模式下顺序错位必须失败");
        QVERIFY2(error.contains(QStringLiteral("不匹配")), qPrintable(error));
        // 序列错位不能顺手把轨迹消费掉。
        QVERIFY(replay.remainingRequests() > 0);
        replay.close();
    }
}

// 宽松模式也必须报"用尽"，不能悄悄返回上一次的值。
void DevicesTest::replayExhaustedReportsError()
{
    const QString dir = testsupport::freshScratchDir(QStringLiteral("devices-replay-exhausted"));
    const QString traceFile = tracePath(dir, QStringLiteral("run.ptlog"));

    {
        RecordingDevice rec(makeSimDevice(), traceFile);
        QString error;
        QVERIFY2(rec.open(&error), qPrintable(error));
        QCOMPARE(rec.query(QStringLiteral("MEAS:VOLT? DC"), 1000, &error).toDouble(), 5.12);
        QCOMPARE(rec.query(QStringLiteral("MEAS:CURR?"), 1000, &error).toDouble(), 0.42);
        rec.close();
    }

    {
        ReplayDevice replay(QStringLiteral("dmm"), traceFile, false);
        QString error;
        QVERIFY2(replay.open(&error), qPrintable(error));
        QCOMPARE(replay.query(QStringLiteral("MEAS:VOLT? DC"), 1000, &error).toDouble(), 5.12);
        QCOMPARE(replay.query(QStringLiteral("MEAS:CURR?"), 1000, &error).toDouble(), 0.42);
        QCOMPARE(replay.remainingRequests(), 0);

        error.clear();
        const QVariant value = replay.query(QStringLiteral("MEAS:VOLT? DC"), 1000, &error);
        QVERIFY2(!value.isValid(), "轨迹用尽后不能返回上一次的值");
        QVERIFY2(error.contains(QStringLiteral("用尽")), qPrintable(error));
        replay.close();
    }
}

QTEST_GUILESS_MAIN(DevicesTest)

#include "test_devices.moc"
