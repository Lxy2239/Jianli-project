#pragma once

// 测试项插件接口。主程序与具体测试逻辑之间唯一的契约。

#include <QtPlugin>

#include "core/Types.h"
#include "core/IDevice.h"

namespace core {

/// 插件执行时能拿到的一切上下文。
/// 注意这里没有暴露 SQLite / 主窗口 / 网络，
/// 插件只能"测量 + 上报"，能力边界清晰，才敢让产线随手加插件。
class ITestContext
{
public:
    virtual ~ITestContext() = default;

    /// 当前被测产品序列号
    virtual QString unitId() const = 0;

    /// 当前测试项配置（params 在这里）
    virtual const ItemSpec& item() const = 0;

    /// 按逻辑名取设备；未配置返回 nullptr
    virtual IDevice* device(const QString& name) = 0;

    /// 上报一个测量值，会入库并可用于追溯/画曲线
    virtual void reportMeasurement(const QString& key, double value,
                                   const QString& unit = QString()) = 0;

    /// 超时/急停时为 true，插件应在长循环里检查并尽早返回
    virtual bool isCancelled() const = 0;

    /// 写一条带上下文的日志
    virtual void log(const QString& message) = 0;
};

/// 一次测试项执行
class ITestItem
{
public:
    virtual ~ITestItem() = default;

    /// 插件唯一 id，测试计划里的 "plugin" 字段与它对应
    virtual QString id() const = 0;

    /// 界面上显示的名字
    virtual QString displayName() const = 0;

    /// 执行测试。实现必须是同步的（引擎跑在独立工作线程里）。
    /// 不允许抛异常跨边界逃逸。
    virtual TestResult execute(ITestContext& ctx) = 0;
};

/// 测试项提供者。引擎只依赖这个接口，
/// 于是单元测试可以塞一个假实现，无需真的去加载插件。
class IItemProvider
{
public:
    virtual ~IItemProvider() = default;
    virtual ITestItem* findItem(const QString& id) = 0;
};

} // namespace core

#define ProTest_ITestItem_iid "com.example.ProTest.ITestItem/1.0"
Q_DECLARE_INTERFACE(core::ITestItem, ProTest_ITestItem_iid)