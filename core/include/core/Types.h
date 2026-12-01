#pragma once

#include <QString>
#include <QList>
#include <QVariantMap>
#include <QMetaType>
#include "core/Export.h"
namespace core {

    /// 单次测试的判定结果
    enum class Verdict {
        Pass,     ///< 合格
        Fail,     ///< 不合格（产品问题）
        Error,    ///< 执行出错（设备/插件/超时，不能算产品坏）
        Skipped   ///< 被跳过（前序失败 / 配置禁用）
    };

    PROTEST_CORE_EXPORT QString verdictToString(Verdict v); //入数据库字段
    PROTEST_CORE_EXPORT Verdict verdictFromString(const QString& s , bool* ok = nullptr);//从数据库/日志中读出字段
    /// 把自定义类型注册进 Qt 元对象系统。
    /// 跨线程（queued）传 TestResult、或用 QSignalSpy 抓信号，都必须先调它。
    PROTEST_CORE_EXPORT void registerMetaTypes();//暂记为登记字段
    /// 一次测量值，用于追溯和画曲线
    struct Measurement {
        QString key;              ///< 例如 "voltage"  name
        double value = 0.0;        //具体数值
        QString unit;             ///< 例如 "V" 测试单位如mv
        qint64 timestampMs = 0;   ///测试时间
    };
    /// 一个测试项的执行结果
    struct  PROTEST_CORE_EXPORT TestResult {
        QString itemId; //测试项名
        Verdict verdict = Verdict::Fail;//默认结果为不合格
        QString message;                    ///< 失败原因 / 附加信息
        qint64 elapsedMs = 0;//测试时间
        QList<Measurement> measurements;//测试值结果列表

        bool isPass() const { return verdict == Verdict::Pass; }

        static TestResult makePass(const QString& itemId, qint64 elapsedMs = 0);
        static TestResult makeFail(const QString& itemId, const QString& message, qint64 elapsedMs = 0);
        static TestResult makeError(const QString& itemId, const QString& message, qint64 elapsedMs = 0);
        static TestResult makeSkipped(const QString& itemId, const QString& message = QString());
    };
    /// 测试项配置（来自测试计划 JSON 的一个条目）
    struct ItemSpec {
        QString id;             ///< 产线侧唯一标识，例如 "voltage_5v"
        QString plugin;         ///< 用哪个插件执行，例如 "voltage"
        bool enabled = true;
        int timeoutMs = 5000;
        QVariantMap params;     ///< 透传给插件的参数
    };
    /// 设备配置
    struct DeviceSpec {
        QString name;           ///< 逻辑名，测试项通过它取设备，例如 "dmm"
        QString driver;         ///< "sim" / "replay" / "recording"
        QVariantMap params;//类似哈希表


        /// replay / recording 用的 trace 文件（已解析成绝对路径）
        QString traceFile;  //配置文件路径
    };
    /// 一份完整的测试计划
    struct TestPlan {
        QString planId;  //计划id
        QString version;  //设备版本
        QString operatorName;//操作名
        QList<DeviceSpec> devices;//设备配置列表
        QList<ItemSpec> items;//测试项配置列表


        bool isValid() const { return !planId.isEmpty() && !items.isEmpty(); }//是否许可执行

        const ItemSpec* findItem(const QString& id) const //查找测试项
        {
            for (const auto& it : items)
                if (it.id == id)
                    return &it;
            return nullptr;
        }
    };
 };
Q_DECLARE_METATYPE(core::TestResult)
