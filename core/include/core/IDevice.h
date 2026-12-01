#pragma once

#include<QString>
#include<QVariant>

#include<atomic>

#include"core/Types.h"

namespace core{

class IDevice
{
public:
    virtual ~IDevice() = default;
    virtual QString name() const = 0;
    virtual bool open(QString* error)=0;
    virtual void close() = 0;
    virtual bool isOpen() const = 0;

    /// 同步查询（发送命令 + 读应答）。
    /// 实现方必须：
    ///   1. 尊重 timeoutMs，超时返回 false 并写 error；
    ///   2. 周期性检查 cancelRequested()，以便被看门狗协作取消。
    virtual QVariant query(const QString& command, int timeoutMs, QString* error) = 0;

    /// 只写不读的命令（例如 "OUTP ON"）
    virtual bool write(const QString& command, QString* error) = 0;

    /// 由执行引擎注入取消标志；设备内部必须在等待循环里轮询它
    /// virtual 是为了让装饰器（RecordingDevice）能转发给被包裹的设备
    virtual void setCancelFlag(const std::atomic_bool* flag) { m_cancelFlag = flag; }
    const std::atomic_bool* cancelFlag() const { return m_cancelFlag; }

protected:
    /// 阻塞等待，但每 10ms 检查一次取消标志；返回 false 表示被取消
    bool cancelRequested() const
    {
        return m_cancelFlag != nullptr && m_cancelFlag->load(std::memory_order_relaxed);
    }

    /// 可被取消打断的 sleep。测试项超时后，靠它把设备从等待里拉出来。
    bool sleepInterruptible(int milliseconds) const;

private:
    const std::atomic_bool* m_cancelFlag = nullptr;
};
/// 设备驱动工厂。新增一种设备 = 新增一个 IDeviceDriver 实现。
class IDeviceDriver
{
public:
    virtual ~IDeviceDriver() = default;
    virtual QString driverId() const = 0;
    virtual IDevice* create(const DeviceSpec& spec, QString* error) = 0;
};
}