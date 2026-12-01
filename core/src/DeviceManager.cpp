#include "core/DeviceManager.h"
#include "core/RecordingDevice.h"   // ← 新增
#include "core/ReplayDevice.h"
#include "core/SimulatedDevice.h"

namespace core {

DeviceManager::DeviceManager(QObject* parent)
    : QObject(parent)
{
}

DeviceManager::~DeviceManager()
{
    closeAll();   // 析构也要关：设备可能还占着串口
}

IDevice* DeviceManager::createDevice(const DeviceSpec& spec, QString* error)
{
    if (spec.driver == QLatin1String("sim"))
        return new SimulatedDevice(spec.name, spec.params);
    if (spec.driver == QLatin1String("replay")) {
        const bool strict = spec.params.value(QStringLiteral("strict"), false).toBool();
        const int delayMs = spec.params.value(QStringLiteral("delayMs"), 0).toInt();
        return new ReplayDevice(spec.name, spec.traceFile, strict, delayMs);
    }

    // ← 新增：录制（装饰器：先造内部设备，再包一层）
    if (spec.driver == QLatin1String("recording")) {
        DeviceSpec inner;
        inner.name = spec.name;
        inner.driver = spec.params.value(QStringLiteral("innerDriver"),
                                         QStringLiteral("sim")).toString();
        inner.params = spec.params.value(QStringLiteral("innerParams")).toMap();
        inner.traceFile = spec.traceFile;

        std::unique_ptr<IDevice> innerDevice(createDevice(inner, error));
        if (!innerDevice)
            return nullptr;
        return new RecordingDevice(std::move(innerDevice), spec.traceFile);
    }
    if (error)
        *error = QStringLiteral("未知的设备驱动: '%1'（设备 %2）").arg(spec.driver, spec.name);
    return nullptr;
}
bool DeviceManager::loadPlan(const TestPlan& plan, QString* error)
{
    closeAll();
    m_entries.clear();

    for (const DeviceSpec& spec : plan.devices) {
        std::unique_ptr<IDevice> dev(createDevice(spec, error));
        if (!dev) {
            m_entries.clear();
            return false;
        }
        Entry e;
        e.name = spec.name;
        e.driver = spec.driver;
        e.device = std::move(dev);
        m_entries.push_back(std::move(e));
    }

    m_created = true;
    return true;
}
bool DeviceManager::openAll(QString* error)
{
    if (!m_created) {
        if (error)
            *error = QStringLiteral("设备尚未从测试计划创建");
        return false;
    }

    for (Entry& e : m_entries) {
        QString localError;
        if (!e.device->open(&localError)) {
            if (error)
                *error = QStringLiteral("打开设备 %1 失败: %2").arg(e.name, localError);
            emit deviceFailed(e.name, localError);
            return false;    // 半开的设备集不是有效环境，直接失败
        }
        emit deviceOpened(e.name, e.driver);
    }
    return true;
}

void DeviceManager::closeAll()
{
    for (Entry& e : m_entries) {
        if (e.device)
            e.device->close();
    }
}

IDevice* DeviceManager::device(const QString& name) const
{
    for (const Entry& e : m_entries) {
        if (e.name == name)
            return e.device.get();
    }
    return nullptr;
}
void DeviceManager::setCancelFlag(const std::atomic_bool* flag)
{
    for (Entry& e : m_entries) {
        if (e.device)
            e.device->setCancelFlag(flag);
    }
}

}; // namespace core