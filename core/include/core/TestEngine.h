#pragma once

#include <QObject>
#include <QString>

#include <atomic>

#include "core/Export.h"
#include "core/ITestItem.h"
#include "core/Types.h"

namespace core {

class DeviceManager;

/// 测试执行引擎。
///
/// 线程模型：
///   · 引擎对象被 moveToThread 到一个工作线程；
///   · 主线程通过 queued connection 触发 run()；
///   · run() 在一次调用里顺序跑完所有测试项（同步模型，好理解也好排查）；
///   · UI 线程只通过信号接收进度，永远不阻塞。
///
/// 超时模型（协作式取消）：
///   · 每个测试项起一个 std::thread 看门狗；
///   · 超时则把 cancelFlag 置位，设备和插件在等待循环里轮询它并尽早返回；
///   · 这是"协作"取消，不是"强制杀死"——插件若不检查标志，仍然无法打断。
///     要获得硬保证，需要把插件放到独立进程里跑（见教程「后续演进」）。
class PROTEST_CORE_EXPORT TestEngine : public QObject
{
    Q_OBJECT
public:
    explicit TestEngine(QObject* parent = nullptr);
    ~TestEngine() override;

    void setPlan(const TestPlan& plan);
    const TestPlan& plan() const { return m_plan; }

    void setDeviceManager(DeviceManager* devices);
    void setItemProvider(IItemProvider* provider);
    void setUnitId(const QString& unitId);
    QString unitId() const { return m_unitId; }

    /// 设备层共享的取消标志
    std::atomic_bool* cancelFlag() { return &m_cancelFlag; }
    bool isRunning() const { return m_running.load(); }

public slots:
    /// 在工作线程里执行整轮测试
    void run();
    /// 任意线程可调用；只置原子标志，不碰 Qt 对象
    void cancel();

signals:
    void runStarted(const QString& planId, const QString& unitId);
    void itemStarted(int index, const QString& itemId, const QString& displayName);
    void itemFinished(int index, const core::TestResult& result);
    void runFinished(int total, int passed, int failed, qint64 elapsedMs);
    void engineMessage(const QString& message);

private:
    TestPlan m_plan;
    DeviceManager* m_devices = nullptr;
    IItemProvider* m_provider = nullptr;
    QString m_unitId;

    std::atomic_bool m_running{false};
    std::atomic_bool m_cancelAll{false};
    std::atomic_bool m_cancelFlag{false};
};

} // namespace core