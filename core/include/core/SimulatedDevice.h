#pragma once

#include <QMap>
#include <QRandomGenerator>
#include <QStringList>
#include "core/IDevice.h"
#include "core/Export.h"
#include "core/IDevice.h"
namespace core {

/// 仿真设备 v1：没有真机也能跑完整流程，这是"可自动化测试"的前提。
///
/// DeviceSpec::params 支持：
///   values   { "命令": 值 }   基础应答；命令支持前缀匹配
class  PROTEST_CORE_EXPORT SimulatedDevice : public IDevice
{
public:
    SimulatedDevice(QString name, const QVariantMap& params);

    QString name() const override;
    bool open(QString* error) override;
    void close() override;
    bool isOpen() const override;
    QVariant query(const QString& command, int timeoutMs, QString* error) override;
    bool write(const QString& command, QString* error) override;

private:
    bool resolve(const QString& command, QVariant* value, QString* error);

    QString m_name;
    QVariantMap m_params;              ///< 原样存着，第 5 阶段要读延迟/抖动/故障率
    QMap<QString, QVariant> m_values;  ///< 命令 → 应答
    QStringList m_failCommands;      // ← v2 新增
    int m_baseDelayMs = 5;           // ← v2 新增
    double m_jitterPercent = 0.0;    // ← v2 新增
    double m_faultRate = 0.0;        // ← v2 新增
    bool m_open = false;
    QRandomGenerator m_rng{42u};     // ← v2 新增：必须是成员，不能每次新建

};

} // namespace core