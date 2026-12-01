// 电压测试插件。
//
// 参数（测试计划 items[].params）：
//   channel   设备逻辑名，默认 "dmm"
//   command   查询命令，默认 "MEAS:VOLT? DC"
//   tolLow    下限
//   tolHigh   上限
//   samples   采样次数，取平均值，默认 1
//
// 这个文件演示了"一个测试项插件"的最小完整形态：
// 声明类 → 实现 ITestItem → 用 Q_PLUGIN_METADATA 暴露给主程序。

#include <QElapsedTimer>
#include <QtPlugin>

#include "core/ITestItem.h"

namespace {

core::TestResult cancelled(const QString& itemId, qint64 elapsedMs)
{
    return core::TestResult::makeError(itemId, QStringLiteral("已取消"), elapsedMs);
}

} // namespace

class VoltageTest final : public QObject, public core::ITestItem
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID ProTest_ITestItem_iid FILE "voltage.json")
    Q_INTERFACES(core::ITestItem)

public:
    QString id() const override { return QStringLiteral("voltage"); }
    QString displayName() const override { return QStringLiteral("电压测量"); }

    core::TestResult execute(core::ITestContext& ctx) override
    {
        QElapsedTimer timer;
        timer.start();

        const QString itemId = ctx.item().id;
        const QVariantMap p = ctx.item().params;
        const QString channel = p.value(QStringLiteral("channel"), QStringLiteral("dmm")).toString();
        const QString command = p.value(QStringLiteral("command"),
                                        QStringLiteral("MEAS:VOLT? DC")).toString();
        const double tolLow = p.value(QStringLiteral("tolLow"), 0.0).toDouble();
        const double tolHigh = p.value(QStringLiteral("tolHigh"), 999.0).toDouble();
        const int samples = qMax(1, p.value(QStringLiteral("samples"), 1).toInt());

        core::IDevice* dev = ctx.device(channel);
        if (!dev) {
            return core::TestResult::makeError(
                itemId, QStringLiteral("设备不存在: %1").arg(channel), timer.elapsed());
        }

        double sum = 0.0;
        for (int i = 0; i < samples; ++i) {
            if (ctx.isCancelled())
                return cancelled(itemId, timer.elapsed());

            QString error;
            const QVariant value = dev->query(command, ctx.item().timeoutMs, &error);
            if (!error.isEmpty())
                return core::TestResult::makeError(itemId, error, timer.elapsed());

            bool ok = false;
            const double reading = value.toDouble(&ok);
            if (!ok) {
                return core::TestResult::makeError(
                    itemId, QStringLiteral("应答不是数值: %1").arg(value.toString()),
                    timer.elapsed());
            }
            sum += reading;
            ctx.reportMeasurement(QStringLiteral("sample"), reading, QStringLiteral("V"));
        }

        const double avg = sum / samples;
        ctx.reportMeasurement(QStringLiteral("voltage_avg"), avg, QStringLiteral("V"));

        const QString detail = QStringLiteral("平均 %1 V（限 [%2, %3]，采样 %4 次）")
                                   .arg(avg, 0, 'f', 4)
                                   .arg(tolLow, 0, 'f', 3)
                                   .arg(tolHigh, 0, 'f', 3)
                                   .arg(samples);

        if (avg < tolLow || avg > tolHigh)
            return core::TestResult::makeFail(itemId, detail, timer.elapsed());

        core::TestResult result = core::TestResult::makePass(itemId, timer.elapsed());
        result.message = detail;
        return result;
    }
};

#include "voltage.moc"