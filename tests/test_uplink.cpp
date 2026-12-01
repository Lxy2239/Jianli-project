// test_uplink.cpp —— 断网续传队列 core::UplinkQueue 的 7 个用例
//
// 这一套要守的其实只有一句话：**待上报记录属于 SQLite，不属于内存。**
// 网络断了不丢数据、恢复了按顺序补传、进程被杀重启后还能接着传。
//
// 三条纪律（写别的异步用例也照抄）：
//   1. 不发真 HTTP。FakeTransport 前 N 次返回失败，`0/1/2/N` 四种场景一个类搞定。
//   2. 假通道**异步**交付结果（QTimer::singleShot(0, ...)）。同步 emit 会让
//      onTransportCompleted 跑在 post() 的栈里，变成递归回调，真实 HTTP 永远不会这样。
//   3. 退避必须压短（setRetryBackoff(100, 250)），否则 CI 上红的是环境不是代码。

#include <QtTest>

#include "TestSupport.h"
#include "core/Storage.h"
#include "core/Uplink.h"

#include <QDateTime>
#include <QJsonObject>
#include <QJsonValue>
#include <QSqlError>
#include <QSqlQuery>
#include <QTimer>
#include <QVariant>

namespace {
/// 外层兜底超时：正常情况下 1 秒内就跑完，10 秒只是防止某个用例死等。
constexpr int kWaitMs = 10000;
} // namespace

/// 假上报通道：前 failTimes 次调用返回失败，之后成功。
/// 同时记录 post() 的调用次数与 payload，供"发了几次/顺序对不对"这类断言使用。
class FakeTransport : public core::IMesTransport
{
    Q_OBJECT
public:
    explicit FakeTransport(int failTimes, QObject* parent = nullptr)
        : core::IMesTransport(parent)
        , m_failTimes(failTimes)
    {
    }

    int calls = 0;
    QList<QJsonObject> received;

    void post(const QJsonObject& payload) override
    {
        ++calls;
        received.append(payload);

        const bool ok = calls > m_failTimes;
        const QString error = ok ? QString() : QStringLiteral("mock: 网络不可达");

        // 异步交付，避免在 post() 的栈里递归回调。
        // （这里直接调用 completed(...) 而不写 emit：emit 是空宏，lambda 里省略更稳。）
        QTimer::singleShot(0, this, [this, ok, error]() { completed(ok, error); });
    }

private:
    int m_failTimes = 0;
};

class UplinkTest : public QObject
{
    Q_OBJECT

private slots:
    // ---- QtTest 的固定槽：每个用例前跑一次 ----
    void init();
    void cleanup();

    // ---- 7 个用例 ----
    void enqueuePersistsToDatabase();
    void flushSendsAndRemoves();
    void failedSendKeepsRecordAndBacksOff();
    void recoversAfterNetworkReturns();
    void drainsBacklogInOrder();
    void survivesRestart();
    void retryBackoffGrowsExponentially();

private:
    /// 上报体的最小形状：只关心 unitId，够断言"发的是哪一条"就行
    static QJsonObject payloadFor(const QString& unitId)
    {
        QJsonObject payload;
        payload.insert(QStringLiteral("unitId"), unitId);
        payload.insert(QStringLiteral("verdict"), QStringLiteral("Pass"));
        payload.insert(QStringLiteral("tsMs"),
                       double(QDateTime::currentMSecsSinceEpoch()));
        return payload;
    }

    /// 测试用快速退避：100ms 起步、250ms 封顶。
    /// 生产是 1s → 2s → 4s …；按真实秒数等，"失败两次再成功"就要 3 秒起，
    /// CI 虚拟机再抖一下就超时 —— 红的是环境，不是代码。
    static void useFastBackoff(core::UplinkQueue& queue)
    {
        queue.setRetryBackoff(100, 250);
    }

    /// 库里那条待上报记录是否已到"可以发"的时刻。
    /// 注意 UplinkQueue::flushNow() 仍尊重 next_attempt_at（takeNextDue 带 <= now 过滤），
    /// 所以"人工催一次"之前必须先等退避到点。
    static bool pendingRowIsDue()
    {
        QSqlQuery q(core::Storage::threadConnection());
        if (!q.exec(QStringLiteral(
                "SELECT next_attempt_at FROM uplink WHERE state='pending' ORDER BY id LIMIT 1"))
            || !q.next()) {
            return false;
        }
        return q.value(0).toLongLong() <= QDateTime::currentMSecsSinceEpoch();
    }

    QString m_dbPath;
};

// ---------------------------------------------------------------------------
// 夹具：每个用例一个**独立的库**
// ---------------------------------------------------------------------------
void UplinkTest::init()
{
    // 兜底：上一用例若在 init 里就失败，cleanup() 不会被调用，
    // 残留连接会让 freshScratchDir() 在 Windows 上删不掉库文件。
    core::Storage::shutdown();

    const char* fn = QTest::currentTestFunction();
    const QString dir = testsupport::freshScratchDir(
        QStringLiteral("uplink_") + QString::fromLatin1(fn ? fn : "case"));
    m_dbPath = dir + QStringLiteral("/uplink.db");

    QString error;
    QVERIFY2(core::Storage::init(m_dbPath, &error), qPrintable(error));

    // uplink 表是产品代码在用的真实表。上个用例哪怕只留 1 条待上报，
    // 下个用例的 pendingCount()==1 就会变成 2 —— 共享状态必须按用例清。
    QSqlDatabase db = core::Storage::threadConnection();
    QSqlQuery q(db);
    QVERIFY2(q.exec(QStringLiteral("DELETE FROM uplink")), qPrintable(q.lastError().text()));
}

void UplinkTest::cleanup()
{
    // 连接名按线程 id 生成，不 shutdown 就会在下一个用例里撞上旧连接。
    core::Storage::shutdown();
}

// ---------------------------------------------------------------------------
// 1. 只入队、不 start()：待上报入库，但一个字节都不上网
// ---------------------------------------------------------------------------
void UplinkTest::enqueuePersistsToDatabase()
{
    FakeTransport transport(0);
    core::UplinkQueue queue(&transport);

    QString error;
    QVERIFY2(queue.enqueue(payloadFor(QStringLiteral("SN-001")), &error), qPrintable(error));

    QCOMPARE(queue.pendingCount(), 1);
    QCOMPARE(queue.isStarted(), false);
    QCOMPARE(transport.calls, 0); // 入库与发送解耦：没 start() 就不许发

    // 给事件循环一点机会：定时器根本没启动，calls 必须一直是 0
    QTest::qWait(50);
    QCOMPARE(transport.calls, 0);
    QCOMPARE(queue.pendingCount(), 1);
}

// ---------------------------------------------------------------------------
// 2. 启动后 1 次成功：sent 到达、记录删除、对端收到的 unitId 正确
// ---------------------------------------------------------------------------
void UplinkTest::flushSendsAndRemoves()
{
    FakeTransport transport(0);
    core::UplinkQueue queue(&transport);
    QSignalSpy sentSpy(&queue, &core::UplinkQueue::sent);

    QVERIFY(queue.enqueue(payloadFor(QStringLiteral("SN-002"))));
    queue.start(50); // start() 内部会把间隔夹到 >=200ms，并且立刻 flush 一次

    QTRY_VERIFY_WITH_TIMEOUT(transport.calls >= 1, kWaitMs);
    QCOMPARE(transport.received.size(), 1);
    QCOMPARE(transport.received.first().value(QStringLiteral("unitId")).toString(),
             QStringLiteral("SN-002"));

    QTRY_VERIFY_WITH_TIMEOUT(queue.pendingCount() == 0, kWaitMs);
    QCOMPARE(sentSpy.count(), 1);
    QCOMPARE(transport.calls, 1); // 成功即删，不会重复发
}

// ---------------------------------------------------------------------------
// 3. 一次失败：记录**不许**消失（数据不丢），且发出 sendFailed
// ---------------------------------------------------------------------------
void UplinkTest::failedSendKeepsRecordAndBacksOff()
{
    FakeTransport transport(1); // 第一次必失败
    core::UplinkQueue queue(&transport);
    useFastBackoff(queue);
    QSignalSpy failedSpy(&queue, &core::UplinkQueue::sendFailed);

    QVERIFY(queue.enqueue(payloadFor(QStringLiteral("SN-003"))));
    queue.start(50);

    QTRY_VERIFY_WITH_TIMEOUT(failedSpy.count() >= 1, kWaitMs);
    queue.stop(); // 停掉自动驱动，下面断言的是"第一次失败"这一刻的状态

    QCOMPARE(transport.calls, 1);
    QCOMPARE(queue.pendingCount(), 1); // 失败不丢数据

    QSqlQuery q(core::Storage::threadConnection());
    QVERIFY2(q.exec(QStringLiteral("SELECT attempts, next_attempt_at, created_at FROM uplink")),
             qPrintable(q.lastError().text()));
    QVERIFY(q.next());
    QCOMPARE(q.value(0).toInt(), 1);
    const qint64 nextAt = q.value(1).toLongLong();
    const qint64 createdAt = q.value(2).toLongLong();

    // 退避真的被写进库：至少要等到 created_at + base 之后才允许再试
    QVERIFY2(nextAt >= createdAt + 100,
             "失败后 next_attempt_at 应被推到 created_at 之后（base=100ms）");
}

// ---------------------------------------------------------------------------
// 4. 断网两次后恢复：人工 flushNow() 一次就能把积压清掉
// ---------------------------------------------------------------------------
void UplinkTest::recoversAfterNetworkReturns()
{
    FakeTransport transport(2); // 前两次失败 = 断网；第三次成功 = 网络回来了
    core::UplinkQueue queue(&transport);
    useFastBackoff(queue);
    QSignalSpy failedSpy(&queue, &core::UplinkQueue::sendFailed);
    QSignalSpy sentSpy(&queue, &core::UplinkQueue::sent);

    QVERIFY(queue.enqueue(payloadFor(QStringLiteral("SN-004"))));
    queue.start(30);

    QTRY_VERIFY_WITH_TIMEOUT(failedSpy.count() >= 2, kWaitMs);
    QCOMPARE(transport.calls, 2);
    QCOMPARE(queue.pendingCount(), 1); // 两次失败，数据还在

    queue.stop(); // 停掉定时器：接下来的成功必须归功于人手 flushNow()

    // 真实接口的 flushNow() 不会无视退避，先等这次退避（250ms 封顶）到点
    QTRY_VERIFY_WITH_TIMEOUT(pendingRowIsDue(), kWaitMs);
    queue.flushNow();

    QTRY_VERIFY_WITH_TIMEOUT(sentSpy.count() >= 1, kWaitMs);
    QCOMPARE(queue.pendingCount(), 0);
    QCOMPARE(transport.calls, 3);
    QCOMPARE(transport.received.size(), 3);
}

// ---------------------------------------------------------------------------
// 5. 三条积压按入队顺序补传
// ---------------------------------------------------------------------------
void UplinkTest::drainsBacklogInOrder()
{
    FakeTransport transport(0);
    core::UplinkQueue queue(&transport);
    useFastBackoff(queue);

    for (int i = 1; i <= 3; ++i) {
        QVERIFY(queue.enqueue(payloadFor(QStringLiteral("SN-10%1").arg(i))));
    }
    QCOMPARE(queue.pendingCount(), 3);
    QCOMPARE(transport.calls, 0); // 还没 start()，只入库

    queue.start(30);
    QTRY_VERIFY_WITH_TIMEOUT(queue.pendingCount() == 0, kWaitMs);

    QCOMPARE(transport.received.size(), 3);
    QCOMPARE(transport.received[0].value(QStringLiteral("unitId")).toString(),
             QStringLiteral("SN-101"));
    QCOMPARE(transport.received[1].value(QStringLiteral("unitId")).toString(),
             QStringLiteral("SN-102"));
    QCOMPARE(transport.received[2].value(QStringLiteral("unitId")).toString(),
             QStringLiteral("SN-103"));
}

// ---------------------------------------------------------------------------
// 6. 重启续传：不 start() 直接析构（模拟进程被杀），新对象照样能发出去
// ---------------------------------------------------------------------------
void UplinkTest::survivesRestart()
{
    FakeTransport beforeRestart(0);
    {
        core::UplinkQueue doomed(&beforeRestart);
        QVERIFY(doomed.enqueue(payloadFor(QStringLiteral("SN-201"))));
        QCOMPARE(doomed.pendingCount(), 1);
        // 不 start()，直接右括号析构 —— 内存里的队列没了，库里的记录还在
    }
    QCOMPARE(beforeRestart.calls, 0);

    // 新对象 + 同一个库：待上报状态来自 SQLite，不来自上一个对象的内存
    FakeTransport afterRestart(0);
    core::UplinkQueue revived(&afterRestart);
    QCOMPARE(revived.pendingCount(), 1);

    QSignalSpy sentSpy(&revived, &core::UplinkQueue::sent);
    revived.start(50);

    QTRY_VERIFY_WITH_TIMEOUT(sentSpy.count() >= 1, kWaitMs);
    QCOMPARE(revived.pendingCount(), 0);
    QCOMPARE(afterRestart.received.size(), 1);
    QCOMPARE(afterRestart.received.first().value(QStringLiteral("unitId")).toString(),
             QStringLiteral("SN-201"));
}

// ---------------------------------------------------------------------------
// 7. 退避真的在指数增长：直接读库，不等真实秒级时间
//    delay = min(maxDelay, base * (1 << min(attempts-1, 5)))
//    100 → 200 → 400(被 250 封顶)
// ---------------------------------------------------------------------------
void UplinkTest::retryBackoffGrowsExponentially()
{
    FakeTransport transport(99); // 永远失败：只验证写进库的数值，不依赖网络
    core::UplinkQueue queue(&transport);
    useFastBackoff(queue);

    struct Sample {
        int attempts = 0;
        qint64 nextAt = 0;
        qint64 createdAt = 0;
        qint64 observedAt = 0;
    };
    QList<Sample> samples;

    // sendFailed 是直连信号：槽在 onTransportCompleted 里同步执行，
    // 此刻读库刚好抓到"刚写进去的" attempts / next_attempt_at。
    connect(&queue, &core::UplinkQueue::sendFailed, this,
            [&samples](qint64, const QString&) {
                const qint64 now = QDateTime::currentMSecsSinceEpoch();
                QSqlQuery q(core::Storage::threadConnection());
                if (!q.exec(QStringLiteral(
                        "SELECT attempts, next_attempt_at, created_at FROM uplink ORDER BY id LIMIT 1"))
                    || !q.next()) {
                    return;
                }
                samples.append(Sample{q.value(0).toInt(),
                                      q.value(1).toLongLong(),
                                      q.value(2).toLongLong(),
                                      now});
            });

    QVERIFY(queue.enqueue(payloadFor(QStringLiteral("SN-301"))));
    queue.start(30);

    QTRY_VERIFY_WITH_TIMEOUT(samples.size() >= 3, kWaitMs);
    queue.stop();

    // attempts 逐次递增
    QCOMPARE(samples[0].attempts, 1);
    QCOMPARE(samples[1].attempts, 2);
    QCOMPARE(samples[2].attempts, 3);

    // 每一次 next_attempt_at 都在 created_at 之后：真的在往后推，不是死循环猛打
    for (int i = 0; i < 3; ++i) {
        QVERIFY2(samples[i].nextAt >= samples[i].createdAt,
                 qPrintable(QStringLiteral("第 %1 次失败：next_attempt_at 应 >= created_at")
                                .arg(i + 1)));
    }

    // 本次退避时长 = next_attempt_at - 失败发生时刻（槽里取的 now 就是那一刻）
    const qint64 d1 = samples[0].nextAt - samples[0].observedAt;
    const qint64 d2 = samples[1].nextAt - samples[1].observedAt;
    const qint64 d3 = samples[2].nextAt - samples[2].observedAt;

    // 窗口故意留宽：Windows 系统时钟粒度、事件循环抖动都会把实测值压小几毫秒，
    // 这里要证的是"100 → 200 → 250(封顶)"这个量级关系，不是毫秒级精确。
    QVERIFY2(d1 >= 70 && d1 <= 110,
             qPrintable(QStringLiteral("第一次退避应≈100ms（base），实际 %1ms").arg(d1)));
    QVERIFY2(d2 >= 150 && d2 <= 215,
             qPrintable(QStringLiteral("第二次退避应≈200ms（base<<1），实际 %1ms").arg(d2)));
    QVERIFY2(d3 >= 200 && d3 <= 260,
             qPrintable(QStringLiteral("第三次退避应被 250ms 封顶，实际 %1ms").arg(d3)));
    QVERIFY2(d2 >= d1 * 3 / 2,
             qPrintable(QStringLiteral("退避必须随 attempts 增长（%1 → %2），否则就是固定间隔猛打")
                            .arg(d1).arg(d2)));

    // 退避时刻在库里必须严格单调递增：真的在往后推
    QVERIFY2(samples[1].nextAt > samples[0].nextAt, "第二次的 next_attempt_at 应更晚");
    QVERIFY2(samples[2].nextAt > samples[1].nextAt, "第三次的 next_attempt_at 应更晚");

    QCOMPARE(queue.pendingCount(), 1); // 三次失败，数据仍在
}

QTEST_GUILESS_MAIN(UplinkTest)

#include "test_uplink.moc"
