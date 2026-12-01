#include "core/TestEngine.h"

#include "core/DeviceManager.h"

#include <QDateTime>
#include <QElapsedTimer>

#include <chrono>
#include <thread>

namespace core {

namespace {

/// 传给插件的上下文实现。只暴露"测量 + 上报"，不暴露数据库和界面。
class EngineContext : public ITestContext
{
public:
    EngineContext(const ItemSpec& spec, QString unitId, DeviceManager* devices,
                  const std::atomic_bool& cancelFlag, QList<Measurement>* sink)
        : m_spec(spec)
        , m_unitId(std::move(unitId))
        , m_devices(devices)
        , m_cancelFlag(cancelFlag)
        , m_sink(sink)
    {
    }

    QString unitId() const override { return m_unitId; }
    const ItemSpec& item() const override { return m_spec; }

    IDevice* device(const QString& name) override
    {
        return m_devices ? m_devices->device(name) : nullptr;
    }

    void reportMeasurement(const QString& key, double value, const QString& unit) override
    {
        Measurement m;
        m.key = key;
        m.value = value;
        m.unit = unit;
        m.timestampMs = QDateTime::currentMSecsSinceEpoch();
        if (m_sink)
            m_sink->append(m);
    }

    bool isCancelled() const override
    {
        return m_cancelFlag.load(std::memory_order_relaxed);
    }

    void log(const QString& message) override
    {
        qInfo().noquote() << QStringLiteral("[%1] %2").arg(m_spec.id, message);
    }

private:
    const ItemSpec& m_spec;
    QString m_unitId;
    DeviceManager* m_devices = nullptr;
    const std::atomic_bool& m_cancelFlag;
    QList<Measurement>* m_sink = nullptr;
};
}// name space
TestEngine::TestEngine(QObject* parent)
    : QObject(parent)
{
}
TestEngine::~TestEngine() = default;

void TestEngine::setPlan(const TestPlan& plan)
{
    m_plan = plan;
}

void TestEngine::setDeviceManager(DeviceManager* devices)
{
    m_devices = devices;
}

void TestEngine::setItemProvider(IItemProvider* provider)
{
    m_provider = provider;
}

void TestEngine::setUnitId(const QString& unitId)
{
    m_unitId = unitId;
}

void TestEngine::cancel()
{
    m_cancelAll.store(true, std::memory_order_relaxed);
    m_cancelFlag.store(true, std::memory_order_relaxed);
}
void TestEngine::run()
{
    if (m_running.exchange(true))
        return;

    m_cancelAll.store(false, std::memory_order_relaxed);
    m_cancelFlag.store(false, std::memory_order_relaxed);

    if (m_devices)
        m_devices->setCancelFlag(&m_cancelFlag);

    const QString unitId = m_unitId.isEmpty()
                               ? QStringLiteral("SN-%1").arg(
                                     QDateTime::currentDateTime().toString(QStringLiteral("HHmmsszzz")))
                               : m_unitId;

    emit runStarted(m_plan.planId, unitId);

    QElapsedTimer total;
    total.start();

    int passed = 0;
    int failed = 0;
    int index = 0;

    for (const ItemSpec& spec : m_plan.items) {
        if (m_cancelAll.load(std::memory_order_relaxed)) {
            emit itemFinished(index, TestResult::makeSkipped(spec.id, QStringLiteral("已取消")));
            ++index;
            continue;
        }

        if (!spec.enabled) {
            emit itemFinished(index, TestResult::makeSkipped(spec.id, QStringLiteral("计划中已禁用")));
            ++index;
            continue;
        }

        ITestItem* item = m_provider ? m_provider->findItem(spec.plugin) : nullptr;
        if (!item) {
            TestResult r = TestResult::makeError(
                spec.id, QStringLiteral("找不到插件 '%1'").arg(spec.plugin));
            ++failed;
            emit itemFinished(index, r);
            ++index;
            continue;
        }

        emit itemStarted(index, spec.id, item->displayName());
        emit engineMessage(QStringLiteral("开始测试项 %1（插件 %2）").arg(spec.id, spec.plugin));

        QElapsedTimer itemTimer;
        itemTimer.start();

        // 看门狗：超时后置取消标志，让设备和插件尽早退出
        std::atomic_bool done{false};
        std::atomic_bool timedOut{false};
        std::thread watchdog([this, &done, &timedOut, &spec]() {
            const auto deadline = std::chrono::steady_clock::now()
            + std::chrono::milliseconds(spec.timeoutMs);
            while (!done.load(std::memory_order_acquire)) {
                if (std::chrono::steady_clock::now() >= deadline) {
                    timedOut.store(true, std::memory_order_relaxed);
                    m_cancelFlag.store(true, std::memory_order_relaxed);
                    return;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        });

        // 注意：测量值先写进 collected，再并回返回值。
        // 不能直接写进 res，因为 res 会被 execute() 的返回对象整体覆盖。
        QList<Measurement> collected;
        EngineContext ctx(spec, unitId, m_devices, m_cancelFlag, &collected);

        TestResult res;
        try {
            res = item->execute(ctx);
        } catch (const std::exception& ex) {
            res = TestResult::makeError(
                spec.id, QStringLiteral("插件抛出异常: %1").arg(QString::fromUtf8(ex.what())));
        } catch (...) {
            res = TestResult::makeError(spec.id, QStringLiteral("插件抛出未知异常"));
        }

        done.store(true, std::memory_order_release);
        watchdog.join();

        res.itemId = spec.id;
        res.elapsedMs = itemTimer.elapsed();
        if (!collected.isEmpty())
            res.measurements.append(collected);

        if (timedOut.load()) {
            res.verdict = Verdict::Error;
            res.message = QStringLiteral("测试项超时（%1ms），已协作取消").arg(spec.timeoutMs);
        }

        if (res.isPass())
            ++passed;
        else if (res.verdict != Verdict::Skipped)
            ++failed;

        qInfo().noquote() << QStringLiteral("[engine] %1 → %2 (%3ms) %4")
                                 .arg(spec.id, verdictToString(res.verdict))
                                 .arg(res.elapsedMs)
                                 .arg(res.message);

        emit itemFinished(index, res);
        ++index;

        // 关键：把"单项超时"的标志复位，否则一次超时会让后面所有项瞬间被取消
        m_cancelFlag.store(m_cancelAll.load(std::memory_order_relaxed),
                           std::memory_order_relaxed);
    }

    emit runFinished(m_plan.items.size(), passed, failed, total.elapsed());
    m_running.store(false);
};
} // namespace CORE