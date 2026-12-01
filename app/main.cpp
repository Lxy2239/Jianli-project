#include <QApplication>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>
#include <QStringList>
#include <QUrl>

#include <cstdio>

#include "MainWindow.h"

#include "core/DeviceManager.h"
#include "core/Logger.h"
#include "core/PluginManager.h"
#include "core/Storage.h"
#include "core/TestEngine.h"
#include "core/TestPlan.h"
#include "core/Types.h"

namespace {

/// 按"用户显式指定 → 可执行目录 → 当前目录"的顺序找一个存在的文件。
/// 最后仍返回 candidate 而不是空串：让报错信息里带上"我期望的路径"。
QString resolvePath(const QString& explicitValue, const QString& appDirRelative,
                    const QString& cwdRelative)
{
    if (!explicitValue.isEmpty())
        return explicitValue;

    const QString appDir = QCoreApplication::applicationDirPath();
    const QString candidate = appDir + QLatin1Char('/') + appDirRelative;
    if (QFileInfo::exists(candidate))
        return candidate;

    if (QFileInfo::exists(cwdRelative))
        return QFileInfo(cwdRelative).absoluteFilePath();

    return candidate; // 交给上层报错，报错里带上期望路径
}

/// 无界面自检：跑一遍计划并返回退出码。
/// 用途：CI 里验证"打好的包真的能跑"，产线换机器后的一键体检。
///   0 = 全部通过；1 = 有测试项失败；2 = 环境/配置问题
int runSelfTest(const QString& pluginDir, const QString& planPath)
{
    core::PluginManager plugins;
    QStringList errors;
    const int loaded = plugins.loadDirectory(pluginDir, &errors);
    qInfo().noquote() << QStringLiteral("[selftest] 插件加载 %1 个（%2）").arg(loaded).arg(pluginDir);
    for (const QString& e : errors)
        qWarning().noquote() << QStringLiteral("[selftest] %1").arg(e);
    if (loaded == 0)
        return 2;

    core::TestPlan plan;
    QString error;
    if (!core::TestPlanLoader::loadFromFile(planPath, &plan, &error)) {
        qCritical().noquote() << QStringLiteral("[selftest] 计划加载失败: %1").arg(error);
        return 2;
    }

    core::DeviceManager devices;
    if (!devices.loadPlan(plan, &error)) {
        qCritical().noquote() << QStringLiteral("[selftest] 设备创建失败: %1").arg(error);
        return 2;
    }
    if (!devices.openAll(&error)) {
        qCritical().noquote() << QStringLiteral("[selftest] 设备打开失败: %1").arg(error);
        return 2;
    }

    core::TestEngine engine;
    engine.setPlan(plan);
    engine.setDeviceManager(&devices);
    engine.setItemProvider(&plugins);
    engine.setUnitId(QStringLiteral("SELFTEST-0001"));

    int total = 0, passed = 0, failed = 0;

    QObject::connect(&engine, &core::TestEngine::itemFinished, &engine,
                     [](int, const core::TestResult& r) {
                         qInfo().noquote() << QStringLiteral("[selftest] %1 -> %2 %3")
                                                  .arg(r.itemId, core::verdictToString(r.verdict), r.message);
                     });
    QObject::connect(&engine, &core::TestEngine::runFinished, &engine,
                     [&](int t, int p, int f, qint64 ms) {
                         total = t; passed = p; failed = f;
                         qInfo().noquote() << QStringLiteral("[selftest] 完成：%1 项，通过 %2，失败 %3，耗时 %4ms")
                                                  .arg(t).arg(p).arg(f).arg(ms);
                     });

    engine.run();
    devices.closeAll();

    if (total == 0)
        return 2;
    return failed == 0 ? 0 : 1;
}

} // namespace

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("ProTest"));
    QApplication::setApplicationVersion(QStringLiteral(PROTEST_APP_VERSION));
    QApplication::setOrganizationName(QStringLiteral("ProTest"));

    // 自定义类型必须在使用队列信号/QSignalSpy 之前注册
    core::registerMetaTypes();

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("ProTest - Qt 产线测试平台（骨架 + 仿真/回放 + 断网续传）"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption({QStringLiteral("plan"),    QStringLiteral("测试计划 JSON 路径"), QStringLiteral("path")});
    parser.addOption({QStringLiteral("db"),      QStringLiteral("SQLite 数据库路径"), QStringLiteral("path")});
    parser.addOption({QStringLiteral("plugins"), QStringLiteral("插件目录"),           QStringLiteral("dir")});
    parser.addOption({QStringLiteral("mes"),     QStringLiteral("MES 上报地址"),       QStringLiteral("url")});
    parser.addOption({QStringLiteral("no-mes"),  QStringLiteral("关闭 MES 上报")});
    parser.addOption({QStringLiteral("self-test"),
                      QStringLiteral("无界面跑一遍测试计划后退出（0=全通过）")});
    parser.process(app);

    const bool selfTest = parser.isSet(QStringLiteral("self-test"));

    const QString appDir = QCoreApplication::applicationDirPath();
    QDir().mkpath(appDir + QStringLiteral("/data"));
    QDir().mkpath(appDir + QStringLiteral("/logs"));

    QString error;
    if (!core::Logger::install(appDir + QStringLiteral("/logs"), &error))
        std::fprintf(stderr, "日志初始化失败: %s\n", qPrintable(error));

    const QString dbPath = parser.value(QStringLiteral("db")).isEmpty()
                               ? appDir + QStringLiteral("/data/protest.db")
                               : parser.value(QStringLiteral("db"));
    if (!core::Storage::init(dbPath, &error)) {
        qCritical().noquote() << QStringLiteral("数据库初始化失败: %1").arg(error);
        if (!selfTest)
            QMessageBox::critical(nullptr, QStringLiteral("数据库初始化失败"), error);
        core::Logger::uninstall();
        return selfTest ? 2 : 1;
    }

    // 保留原有的三级回退：显式指定 → exe 旁的 plugins/ → 当前目录的 plugins/
    const QString pluginDir = resolvePath(parser.value(QStringLiteral("plugins")),
                                          QStringLiteral("plugins"),
                                          QStringLiteral("plugins"));

    const QString planPath = resolvePath(parser.value(QStringLiteral("plan")),
                                         QStringLiteral("config/testplan.json"),
                                         QStringLiteral("config/testplan.json"));

    QUrl mesUrl;
    if (parser.isSet(QStringLiteral("mes")))
        mesUrl = QUrl(parser.value(QStringLiteral("mes")));
    else if (!parser.isSet(QStringLiteral("no-mes")))
        mesUrl = QUrl(QStringLiteral("http://127.0.0.1:8899/api/v1/results"));

    qInfo().noquote() << QStringLiteral("ProTest %1 启动").arg(QStringLiteral(PROTEST_APP_VERSION));
    qInfo().noquote() << QStringLiteral("  计划目录: %1").arg(QFileInfo(planPath).absolutePath());
    qInfo().noquote() << QStringLiteral("  插件目录: %1").arg(pluginDir);
    qInfo().noquote() << QStringLiteral("  数据库  : %1").arg(core::Storage::databasePath());
    qInfo().noquote() << QStringLiteral("  MES     : %1")
                             .arg(mesUrl.isEmpty() ? QStringLiteral("(关闭)") : mesUrl.toString());

    if (selfTest) {
        const int rc = runSelfTest(pluginDir, planPath);
        qInfo().noquote() << QStringLiteral("[selftest] 退出码 %1").arg(rc);
        core::Storage::shutdown();
        core::Logger::uninstall();
        return rc;
    }

    MainWindow window(pluginDir, planPath, mesUrl);
    window.show();

    const int rc = app.exec();

    core::Storage::shutdown();
    core::Logger::uninstall();
    return rc;
}
