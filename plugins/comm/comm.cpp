// 通信回环插件：先 write 再 query，验证被测板(UUT)的命令通道。
// 这是唯一一个同时用到 IDevice::write 与 query 的插件，
// 也让"录制/回放"里既有纯写命令、又有问答命令。

#include <QElapsedTimer>
#include <QtPlugin>

#include "core/ITestItem.h"

class CommLoopbackTest final : public QObject, public core::ITestItem
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID ProTest_ITestItem_iid FILE "comm.json")
    Q_INTERFACES(core::ITestItem)

public:
    QString id() const override { return QStringLiteral("comm"); }
    QString displayName() const override { return QStringLiteral("通信回环"); }

    core::TestResult execute(core::ITestContext& ctx) override
    {
        QElapsedTimer timer;
        timer.start();

        const QString itemId = ctx.item().id;
        const QVariantMap p = ctx.item().params;
        const QString channel = p.value(QStringLiteral("channel"), QStringLiteral("dut")).toString();
        const QString writeCmd = p.value(QStringLiteral("writeCommand"),
                                         QStringLiteral("PING")).toString();
        const QString queryCmd = p.value(QStringLiteral("queryCommand"),
                                         QStringLiteral("PING?")).toString();
        const QString expect = p.value(QStringLiteral("expect"),
                                       QStringLiteral("PONG")).toString();

        core::IDevice* dev = ctx.device(channel);
        if (!dev) {
            return core::TestResult::makeError(
                itemId, QStringLiteral("设备不存在: %1").arg(channel), timer.elapsed());
        }

        if (ctx.isCancelled())
            return core::TestResult::makeError(itemId, QStringLiteral("已取消"), timer.elapsed());

        QString error;
        if (!dev->write(writeCmd, &error))
            return core::TestResult::makeError(itemId, error, timer.elapsed());

        if (ctx.isCancelled())
            return core::TestResult::makeError(itemId, QStringLiteral("已取消"), timer.elapsed());

        const QVariant value = dev->query(queryCmd, ctx.item().timeoutMs, &error);
        if (!error.isEmpty())
            return core::TestResult::makeError(itemId, error, timer.elapsed());

        const QString actual = value.toString();
        const QString detail = QStringLiteral("发送 %1 / 收到 %2").arg(writeCmd, actual);

        if (actual.trimmed() != expect) {
            return core::TestResult::makeFail(
                itemId, QStringLiteral("%1，期望 %2").arg(detail, expect), timer.elapsed());
        }

        core::TestResult result = core::TestResult::makePass(itemId, timer.elapsed());
        result.message = detail;
        return result;
    }
};

#include "comm.moc"