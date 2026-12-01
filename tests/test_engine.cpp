// test_engine.cpp —— core::TestEngine 的单元测试（8 个用例）。
//
// 这一组**完全不加载插件**：FakeItem + FakeProvider 两个手写假实现，
// 让一个类扮演 8 种插件，于是引擎的每条分支都能被单独盯住。
// 这正是 IItemProvider 这个接口存在的意义。
//
// 注意 `run()` 是在调用线程里同步跑完的（引擎的线程模型是"被 moveToThread
// 到工作线程后调用"，测试里不移动线程，于是信号是直连、QSignalSpy 立刻收到），
// 所以这里不需要 QTest::qWait / QTRY_*，看门狗超时也只花几十毫秒。

#include <QtTest>

#include <QElapsedTimer>
#include <QHash>
#include <QSignalSpy>
#include <QThread>

#include <functional>
#include <stdexcept>
#include <utility>

// 本套件不落盘，但保留与其他套件一致的 include 约定；
// initTestCase 会用它建一次临时目录，把"构建目录可写"这个前提尽早暴露出来。
#include "TestSupport.h"

#include "core/ITestItem.h"
#include "core/TestEngine.h"
#include "core/Types.h"

namespace {

using core::IItemProvider;
using core::ITestContext;
using core::ITestItem;
using core::ItemSpec;
using core::TestEngine;
using core::TestPlan;
using core::TestResult;
using core::Verdict;

/// 造一条测试项配置：id 是产线侧标识，plugin 决定用哪个假插件。
ItemSpec makeItem(const QString& id, const QString& plugin, int timeoutMs = 5000)
{
    ItemSpec spec;
    spec.id = id;
    spec.plugin = plugin;
    spec.enabled = true;
    spec.timeoutMs = timeoutMs;
    return spec;
}

/// 引擎只读 planId 和 items，其余字段给个能过 isValid() 的占位值。
TestPlan planWith(const QList<ItemSpec>& items)
{
    TestPlan plan;
    plan.planId = QStringLiteral("plan-engine-test");
    plan.version = QStringLiteral("1.0");
    plan.items = items;
    return plan;
}

/// 一个类扮演 8 种插件：行为是**用例现场给的 lambda**，FakeItem 一辈子不用改。
/// 为什么不用 enum Mode + switch：每加一种行为就要改一次 execute()，
/// 而 lambda 让每个用例只需要"造 FakeItem、塞进 provider、跑"三步。
class FakeItem : public ITestItem
{
public:
    QString m_id;
    QString m_name;
    std::function<TestResult(ITestContext&)> m_body;

    explicit FakeItem(QString id, QString name,
                      std::function<TestResult(ITestContext&)> body = nullptr)
        : m_id(std::move(id))
        , m_name(std::move(name))
        , m_body(std::move(body))
    {
    }

    QString id() const override { return m_id; }
    QString displayName() const override { return m_name; }

    TestResult execute(ITestContext& ctx) override
    {
        // m_body 为空 = "这个项就是直接通过"。
        // 像 disabledItemIsSkipped 这种用例根本不关心项内部做什么，
        // 传 nullptr 比传一个空 lambda 更清楚地表达"这不重要"——
        // 而且它是个哨兵：万一引擎错误地调用了被禁用的项，结果会变成 Pass，
        // 用例立刻失败（引擎正确时必须是 Skipped）。
        if (!m_body)
            return TestResult::makePass(ctx.item().id);
        return m_body(ctx);
    }
};

/// 引擎只依赖 IItemProvider::findItem，于是假实现只有一行；
/// 按 id 查找是 O(1)，找不到返回空。裸指针是因为 FakeItem 是栈对象，
/// 生命周期由用例自己管——测试里这比智能指针简单。
class FakeProvider : public IItemProvider
{
public:
    QHash<QString, ITestItem*> items;

    ITestItem* findItem(const QString& id) override { return items.value(id, nullptr); }
};

/// 协作式慢插件：在循环里检查 isCancelled()，可被看门狗打断。
/// 这是"协作取消"而不是"强制杀死"——插件不检查标志就无法打断。
TestResult slowCooperative(ITestContext& ctx)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 2000) {
        if (ctx.isCancelled())
            return TestResult::makeError(ctx.item().id, QStringLiteral("被取消"));
        QThread::msleep(5);
    }
    return TestResult::makePass(ctx.item().id);
}

/// 从 QSignalSpy 里取第 n 次 itemFinished 的第 2 个参数（第 1 个是 index）。
TestResult resultAt(const QSignalSpy& spy, int n)
{
    return spy.at(n).at(1).value<TestResult>();
}

} // namespace

class EngineTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    void runsAllItemsAndCountsPass();
    void missingPluginIsAnError();
    void disabledItemIsSkipped();
    void timeoutMarksItemAsError();
    void timeoutDoesNotPoisonFollowingItems();
    void cancelSkipsRemainingItems();
    void measurementsAreCollected();
    void pluginExceptionBecomesError();
};

void EngineTest::initTestCase()
{
    // 跨线程/队列传 TestResult、或用 QSignalSpy 抓含 TestResult 的信号，都必须先登记。
    core::registerMetaTypes();

    // 构建目录可写是 TestSupport 的前提，尽早暴露（失败信息比后面莫名其妙的断言清楚）。
    QVERIFY(QDir(testsupport::freshScratchDir(QStringLiteral("test_engine"))).exists());
}

/// 守：正常路径。2 项全过时 runFinished(2, 2, 0)，且 itemFinished 恰好 2 次
/// （漏发、多发、把 skipped 混进来都会被这条抓住）。
void EngineTest::runsAllItemsAndCountsPass()
{
    FakeItem a(QStringLiteral("pass_a"), QStringLiteral("一个必然通过的项"));
    FakeItem b(QStringLiteral("pass_b"), QStringLiteral("另一个必然通过的项"));

    FakeProvider provider;
    provider.items.insert(QStringLiteral("pass_a"), &a);
    provider.items.insert(QStringLiteral("pass_b"), &b);

    TestEngine engine;
    engine.setPlan(planWith({makeItem(QStringLiteral("i1"), QStringLiteral("pass_a")),
                             makeItem(QStringLiteral("i2"), QStringLiteral("pass_b"))}));
    engine.setItemProvider(&provider);
    engine.setUnitId(QStringLiteral("SN-ENGINE-0001"));

    QSignalSpy itemDone(&engine, &TestEngine::itemFinished);
    QSignalSpy runDone(&engine, &TestEngine::runFinished);

    engine.run();

    QCOMPARE(itemDone.count(), 2);
    QCOMPARE(runDone.count(), 1);

    const QList<QVariant> summary = runDone.at(0);
    QCOMPARE(summary.at(0).toInt(), 2); // total
    QCOMPARE(summary.at(1).toInt(), 2); // passed
    QCOMPARE(summary.at(2).toInt(), 0); // failed
    QVERIFY(summary.at(3).toLongLong() >= 0); // elapsedMs

    QCOMPARE(resultAt(itemDone, 0).verdict, Verdict::Pass);
    QCOMPARE(resultAt(itemDone, 1).verdict, Verdict::Pass);
    QCOMPARE(resultAt(itemDone, 1).itemId, QStringLiteral("i2"));
    QVERIFY(!engine.isRunning());
}

/// 守：计划里的 plugin 在 provider 里不存在时，必须是**一个 Error 结果**，
/// 既不是崩溃，也不是静默跳过——静默跳过会让"配置写错"在产线上伪装成通过。
void EngineTest::missingPluginIsAnError()
{
    FakeProvider provider; // 故意空着：一个插件都不给

    TestEngine engine;
    engine.setPlan(planWith({makeItem(QStringLiteral("i1"), QStringLiteral("no_such_plugin"))}));
    engine.setItemProvider(&provider);

    QSignalSpy itemDone(&engine, &TestEngine::itemFinished);
    QSignalSpy runDone(&engine, &TestEngine::runFinished);

    engine.run();

    QCOMPARE(itemDone.count(), 1);
    const TestResult r = resultAt(itemDone, 0);
    QCOMPARE(r.verdict, Verdict::Error);
    QVERIFY2(r.message.contains(QStringLiteral("插件")), qPrintable(r.message));

    // 整体统计里必须算 1 个失败，而不是"跳过"
    QCOMPARE(runDone.at(0).at(0).toInt(), 1); // total
    QCOMPARE(runDone.at(0).at(1).toInt(), 0); // passed
    QCOMPARE(runDone.at(0).at(2).toInt(), 1); // failed
}

/// 守：enabled=false 的项发 Skipped，且**根本不调用插件**。
/// provider 里塞的是 m_body=nullptr 的哨兵项：真被调用了结果会变 Pass，
/// 于是"禁用没生效"这个 bug 会立刻暴露。
void EngineTest::disabledItemIsSkipped()
{
    FakeItem enabledItem(QStringLiteral("enabled_item"), QStringLiteral("启用的项"));
    FakeItem disabledItem(QStringLiteral("disabled_item"), QStringLiteral("禁用的项"));

    FakeProvider provider;
    provider.items.insert(QStringLiteral("enabled_item"), &enabledItem);
    provider.items.insert(QStringLiteral("disabled_item"), &disabledItem);

    ItemSpec off = makeItem(QStringLiteral("i2"), QStringLiteral("disabled_item"));
    off.enabled = false;

    TestEngine engine;
    engine.setPlan(planWith({makeItem(QStringLiteral("i1"), QStringLiteral("enabled_item")), off}));
    engine.setItemProvider(&provider);

    QSignalSpy itemDone(&engine, &TestEngine::itemFinished);
    QSignalSpy runDone(&engine, &TestEngine::runFinished);

    engine.run();

    QCOMPARE(itemDone.count(), 2);
    QCOMPARE(resultAt(itemDone, 0).verdict, Verdict::Pass);
    QCOMPARE(resultAt(itemDone, 1).verdict, Verdict::Skipped);
    QCOMPARE(resultAt(itemDone, 1).itemId, QStringLiteral("i2"));

    // 跳过既不算过硬也不算失败
    QCOMPARE(runDone.at(0).at(1).toInt(), 1); // passed
    QCOMPARE(runDone.at(0).at(2).toInt(), 0); // failed
}

/// 守：看门狗真的会打断慢插件。60ms 超时的项跑 2 秒的协作式慢插件，
/// 结果必须是 Error、消息含"超时"，而且**墙钟远小于 2 秒**。
/// 只断言结果是不够的：等满 2 秒再报超时也能得到同样的 Error，那是假超时，
/// 所以这里必须同时断言"用时"。
void EngineTest::timeoutMarksItemAsError()
{
    FakeItem slow(QStringLiteral("slow"), QStringLiteral("慢插件"), slowCooperative);

    FakeProvider provider;
    provider.items.insert(QStringLiteral("slow"), &slow);

    TestEngine engine;
    engine.setPlan(planWith({makeItem(QStringLiteral("v1"), QStringLiteral("slow"), 60)}));
    engine.setItemProvider(&provider);

    QSignalSpy itemDone(&engine, &TestEngine::itemFinished);

    QElapsedTimer wall;
    wall.start();
    engine.run();
    const qint64 wallMs = wall.elapsed();

    QCOMPARE(itemDone.count(), 1);
    const TestResult r = resultAt(itemDone, 0);
    QCOMPARE(r.verdict, Verdict::Error);
    QVERIFY2(r.message.contains(QStringLiteral("超时")), qPrintable(r.message));

    // 阈值 1500ms 的理由：
    //   理论耗时 ≈ 60ms 超时 + 看门狗 2ms 轮询 + 插件 5ms 检查粒度 ≈ 70ms；
    //   1500ms 给了 20 倍余量，足够吸收 CI 上的调度抖动/杀毒扫描/冷启动，
    //   又远小于慢插件的 2000ms——"等满 2 秒再报超时"的假实现一定会超阈值。
    QVERIFY2(wallMs < 1500, qPrintable(QStringLiteral("看门狗应在超时后很快结束，实际 %1ms")
                                           .arg(wallMs)));
}

/// 守：**单项超时不许污染后面的项**。
/// 第 7 阶段的设计里超时靠"置取消标志 → 插件轮询 → 提前返回"实现；
/// 如果引擎在置位后忘了复位，下一项一进 execute 就看见 isCancelled()==true，
/// 直接返回"被取消"。现象是：第一项超时之后，后面全部莫名其妙失败——
/// 肉眼极难发现（看起来像"设备不稳"）。这条锁的不是功能，是一段曾经的伤。
void EngineTest::timeoutDoesNotPoisonFollowingItems()
{
    FakeItem slow(QStringLiteral("slow"), QStringLiteral("Slow"), slowCooperative);
    FakeItem quick(QStringLiteral("quick"), QStringLiteral("Quick"), [](ITestContext& ctx) {
        return TestResult::makePass(ctx.item().id);
    });

    FakeProvider provider;
    provider.items.insert(QStringLiteral("slow"), &slow);
    provider.items.insert(QStringLiteral("quick"), &quick);

    TestEngine engine;
    engine.setPlan(planWith({makeItem(QStringLiteral("v1"), QStringLiteral("slow"), 60),
                             makeItem(QStringLiteral("v2"), QStringLiteral("quick"))}));
    engine.setItemProvider(&provider);

    QSignalSpy itemDone(&engine, &TestEngine::itemFinished);
    engine.run();

    QCOMPARE(itemDone.count(), 2);
    QCOMPARE(resultAt(itemDone, 0).verdict, Verdict::Error);
    // 关键：超时后取消标志必须复位，否则第二项会被误取消
    QCOMPARE(resultAt(itemDone, 1).verdict, Verdict::Pass);
    QCOMPARE(resultAt(itemDone, 1).itemId, QStringLiteral("v2"));
}

/// 守：第一项里调 engine.cancel()（急停），剩余项必须变成 Skipped 而不是继续跑。
void EngineTest::cancelSkipsRemainingItems()
{
    TestEngine engine;

    // lambda 捕获 engine 的地址：done 的第一项模拟"操作员拍了急停"
    FakeItem first(QStringLiteral("first"), QStringLiteral("第一项"),
                   [&engine](ITestContext& ctx) {
                       engine.cancel();
                       return TestResult::makePass(ctx.item().id);
                   });
    FakeItem second(QStringLiteral("second"), QStringLiteral("第二项"));

    FakeProvider provider;
    provider.items.insert(QStringLiteral("first"), &first);
    provider.items.insert(QStringLiteral("second"), &second);

    engine.setPlan(planWith({makeItem(QStringLiteral("i1"), QStringLiteral("first")),
                             makeItem(QStringLiteral("i2"), QStringLiteral("second"))}));
    engine.setItemProvider(&provider);

    QSignalSpy itemDone(&engine, &TestEngine::itemFinished);
    QSignalSpy runDone(&engine, &TestEngine::runFinished);

    engine.run();

    QCOMPARE(itemDone.count(), 2);
    // 已经跑完的那项保留自己的结论，不能被事后改成 Skipped
    QCOMPARE(resultAt(itemDone, 0).verdict, Verdict::Pass);
    QCOMPARE(resultAt(itemDone, 1).verdict, Verdict::Skipped);
    QCOMPARE(resultAt(itemDone, 1).itemId, QStringLiteral("i2"));

    QCOMPARE(runDone.at(0).at(1).toInt(), 1); // passed
    QCOMPARE(runDone.at(0).at(2).toInt(), 0); // failed：取消不计失败
}

/// 守：插件通过 reportMeasurement 上报的值必须原样进结果。
/// 引擎里有个坑：测量值先写进 collected 再并回返回值，因为 execute() 的返回
/// 对象会整体覆盖 res；这条用例就是防止有人"简化"掉那段并回。
void EngineTest::measurementsAreCollected()
{
    FakeItem meas(QStringLiteral("meas"), QStringLiteral("上报测量的项"),
                  [](ITestContext& ctx) {
                      ctx.reportMeasurement(QStringLiteral("voltage"), 5.0, QStringLiteral("V"));
                      ctx.reportMeasurement(QStringLiteral("current"), 1.25, QStringLiteral("A"));
                      return TestResult::makePass(ctx.item().id);
                  });

    FakeProvider provider;
    provider.items.insert(QStringLiteral("meas"), &meas);

    TestEngine engine;
    engine.setPlan(planWith({makeItem(QStringLiteral("m1"), QStringLiteral("meas"))}));
    engine.setItemProvider(&provider);

    QSignalSpy itemDone(&engine, &TestEngine::itemFinished);
    engine.run();

    QCOMPARE(itemDone.count(), 1);
    const TestResult r = resultAt(itemDone, 0);
    QCOMPARE(r.verdict, Verdict::Pass);
    QCOMPARE(r.measurements.size(), 2);

    QCOMPARE(r.measurements.at(0).key, QStringLiteral("voltage"));
    QCOMPARE(r.measurements.at(0).value, 5.0);
    QCOMPARE(r.measurements.at(0).unit, QStringLiteral("V"));

    QCOMPARE(r.measurements.at(1).key, QStringLiteral("current"));
    QCOMPARE(r.measurements.at(1).value, 1.25);
    QCOMPARE(r.measurements.at(1).unit, QStringLiteral("A"));
}

/// 守：**异常不许跨插件边界逃逸**。插件抛 std::runtime_error 时引擎必须兜住，
/// 该项变 Error 且消息含"异常"；否则异常会穿过 run() 打死工作线程。
void EngineTest::pluginExceptionBecomesError()
{
    FakeItem boom(QStringLiteral("boom"), QStringLiteral("会抛异常的项"),
                  [](ITestContext&) -> TestResult {
                      throw std::runtime_error("模拟插件内部爆炸");
                  });

    FakeProvider provider;
    provider.items.insert(QStringLiteral("boom"), &boom);

    TestEngine engine;
    engine.setPlan(planWith({makeItem(QStringLiteral("e1"), QStringLiteral("boom"))}));
    engine.setItemProvider(&provider);

    QSignalSpy itemDone(&engine, &TestEngine::itemFinished);
    QSignalSpy runDone(&engine, &TestEngine::runFinished);

    // 只要异常漏出 run()，QTest 会把它当成未捕获异常直接判崩溃
    engine.run();

    QCOMPARE(itemDone.count(), 1);
    const TestResult r = resultAt(itemDone, 0);
    QCOMPARE(r.verdict, Verdict::Error);
    QCOMPARE(r.itemId, QStringLiteral("e1"));
    QVERIFY2(r.message.contains(QStringLiteral("异常")), qPrintable(r.message));

    QCOMPARE(runDone.at(0).at(2).toInt(), 1); // failed
}

QTEST_GUILESS_MAIN(EngineTest)

#include "test_engine.moc"
