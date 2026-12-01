// 电流测试插件：单边限（只要不超过上限）。
// 演示"同一份框架、不同判定规则"，说明判定逻辑属于插件而不是引擎。

#include <QElapsedTimer>
#include <QtPlugin>

#include "core/ITestItem.h"

class CurrentTest final : public QObject, public core::ITestItem
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID ProTest_ITestItem_iid FILE "current.json")
    Q_INTERFACES(core::ITestItem)

public:
    QString id() const override { return QStringLiteral("current"); }
    QString displayName() const override { return QStringLiteral("静态电流"); }

    core::TestResult execute(core::ITestContext& ctx) override
    {
        QElapsedTimer timer;
        timer.start();

        const QString itemId = ctx.item().id;
        const QVariantMap p = ctx.item().params;
        const QString channel = p.value(QStringLiteral("channel"), QStringLiteral("dmm")).toString();
        const QString command = p.value(QStringLiteral("command"),
                                        QStringLiteral("MEAS:CURR?")).toString();
        const double maxCurrent = p.value(QStringLiteral("maxCurrent"), 1.0).toDouble();

        core::IDevice* dev = ctx.device(channel);
        if (!dev) {
            return core::TestResult::makeError(
                itemId, QStringLiteral("设备不存在: %1").arg(channel), timer.elapsed());
        }

        if (ctx.isCancelled())
            return core::TestResult::makeError(itemId, QStringLiteral("已取消"), timer.elapsed());

        QString error;
        const QVariant value = dev->query(command, ctx.item().timeoutMs, &error);
        if (!error.isEmpty())
            return core::TestResult::makeError(itemId, error, timer.elapsed());

        bool ok = false;
        const double amps = value.toDouble(&ok);
        if (!ok) {
            return core::TestResult::makeError(
                itemId, QStringLiteral("应答不是数值: %1").arg(value.toString()), timer.elapsed());
        }

        ctx.reportMeasurement(QStringLiteral("current"), amps, QStringLiteral("A"));

        const QString detail =
            QStringLiteral("%1 A（上限 %2 A）").arg(amps, 0, 'f', 4).arg(maxCurrent, 0, 'f', 3);

        if (amps > maxCurrent)
            return core::TestResult::makeFail(itemId, detail, timer.elapsed());

        core::TestResult result = core::TestResult::makePass(itemId, timer.elapsed());
        result.message = detail;
        return result;
    }
};

#include "current.moc"