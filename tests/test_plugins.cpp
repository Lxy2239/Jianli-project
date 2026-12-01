// 插件加载测试：唯一一个真的去 LoadLibrary 编译产物的套件。
// 它保证 plugins/ 下每个 dll 的 IID、接口实现、id 唯一性都是对的。
//
// 注意：这里用的目录是 tests/CMakeLists.txt 注入的 PROTEST_PLUGIN_DIR（= <build>/bin/plugins）。
// 插件没编译时这个套件必然红，所以失败信息里要能直接看出"是目录不对还是插件没编"。

#include <QtTest>

#include <QDir>
#include <QFileInfo>
#include <QLibrary>
#include <QPluginLoader>

#include "TestSupport.h"
#include "core/PluginManager.h"

using namespace core;

namespace {

/// 目录里所有"看起来是库"的文件名（voltage.dll / libvoltage.so …）
QStringList libraryNames(const QString& dirPath)
{
    QStringList names;
    const QFileInfoList files = QDir(dirPath).entryInfoList(QDir::Files | QDir::NoDotAndDotDot);
    for (const QFileInfo& fi : files) {
        if (QLibrary::isLibrary(fi.fileName()))
            names.append(fi.fileName());
    }
    names.sort();
    return names;
}

/// 失败时贴到断言里的现场说明：直接把"目录不存在 / 目录是空的 / 只有部分插件"区分开
QString pluginDirHint()
{
    const QString dirPath = QStringLiteral(PROTEST_PLUGIN_DIR);
    const QString head = QStringLiteral("PROTEST_PLUGIN_DIR=%1").arg(dirPath);

    if (!QDir(dirPath).exists())
        return head + QStringLiteral("：目录不存在（构建目录挪过？这个宏由 tests/CMakeLists.txt 注入）");

    const QStringList libs = libraryNames(dirPath);
    if (libs.isEmpty()) {
        return head + QStringLiteral("：目录是空的，插件没编译出来。"
                                     "先构建 plugin_voltage / plugin_current / plugin_comm（或整个工程）");
    }
    return head + QStringLiteral("：目录里只有 [%1]，期望恰好是 voltage / current / comm 三个插件")
                      .arg(libs.join(QStringLiteral(", ")));
}

/// 统一的"没加载够"失败文案：数量 + 加载错误 + 目录现场，一眼能看出是"没编插件"还是"IID 写错"
QString loadFailureMessage(const QString& context, int count, const QStringList& errors)
{
    QString message = QStringLiteral("%1：期望加载 3 个插件，实际 %2 个").arg(context).arg(count);
    if (!errors.isEmpty())
        message += QStringLiteral("；加载错误: %1").arg(errors.join(QStringLiteral(" | ")));
    return message + QStringLiteral(" | ") + pluginDirHint();
}

} // namespace

class TestPlugins : public QObject
{
    Q_OBJECT

private slots:
    void loadsAllBuiltPlugins()
    {
        const QString dirPath = QStringLiteral(PROTEST_PLUGIN_DIR);

        PluginManager manager;
        QStringList errors;
        const int count = manager.loadDirectory(dirPath, &errors);

        // 先看 errors：IID 不对、加载失败、id 重复都会被记在这里
        QVERIFY2(errors.isEmpty(),
                 qPrintable(QStringLiteral("加载插件时出错：%1 | %2")
                                .arg(errors.join(QStringLiteral(" | ")), pluginDirHint())));

        // 数量写死是故意的：插件数量一变，这条先红，逼人回来看一眼测试
        QVERIFY2(count == 3, qPrintable(loadFailureMessage(QStringLiteral("插件数量不对"), count, errors)));

        // id 唯一 + 齐全：恰好这三个，排序后逐个比对
        const QStringList expected{QStringLiteral("comm"), QStringLiteral("current"),
                                   QStringLiteral("voltage")};
        const QStringList ids = manager.availableIds();
        QVERIFY2(ids == expected,
                 qPrintable(QStringLiteral("加载到的 id 是 [%1]，期望 [%2]（缺一个/多一个/重名都会在这里红）")
                                .arg(ids.join(QStringLiteral(", ")),
                                     expected.join(QStringLiteral(", ")))));
        QCOMPARE(manager.count(), 3);

        // IID 正确：PluginManager 对 IID 不匹配的 dll 是"跳过 + 记 error"，
        // 只断言 count 的话，报错会指向"少加载了一个"，看不出是 IID 写错了。
        const QFileInfoList files = QDir(dirPath).entryInfoList(QDir::Files | QDir::NoDotAndDotDot);
        for (const QFileInfo& fi : files) {
            if (!QLibrary::isLibrary(fi.fileName()))
                continue;
            QPluginLoader loader(fi.absoluteFilePath());
            const QString iid = loader.metaData().value(QStringLiteral("IID")).toString();
            QVERIFY2(iid == QLatin1String(ProTest_ITestItem_iid),
                     qPrintable(QStringLiteral("%1 的 IID 是 '%2'，期望 '%3'")
                                    .arg(fi.fileName(),
                                         iid.isEmpty() ? QStringLiteral("无") : iid,
                                         QLatin1String(ProTest_ITestItem_iid))));
        }
    }

    void pluginsReportNames()
    {
        PluginManager manager;
        QStringList errors;
        const int count = manager.loadDirectory(QStringLiteral(PROTEST_PLUGIN_DIR), &errors);
        QVERIFY2(count == 3,
                 qPrintable(loadFailureMessage(QStringLiteral("加载插件失败"), count, errors)));

        // 界面上要显示名字：三个插件都必须给出非空 displayName
        for (const QString& id : manager.availableIds()) {
            ITestItem* item = manager.findItem(id);
            QVERIFY2(item != nullptr, qPrintable(QStringLiteral("findItem('%1') 返回空").arg(id)));
            QCOMPARE(item->id(), id);
            QVERIFY2(!item->displayName().isEmpty(),
                     qPrintable(QStringLiteral("插件 '%1' 的 displayName 为空").arg(id)));
        }

        // 单独确认 voltage 这个具体插件（教程点名的那一个）
        ITestItem* voltage = manager.findItem(QStringLiteral("voltage"));
        QVERIFY2(voltage != nullptr, qPrintable(pluginDirHint()));
        QCOMPARE(voltage->id(), QStringLiteral("voltage"));
        QVERIFY2(!voltage->displayName().isEmpty(),
                 qPrintable(QStringLiteral("voltage 插件 displayName 为空")));
    }

    void missingDirectoryIsReported()
    {
        // 用一个"确定不存在"的目录：先清掉再查，避免踩上残留
        const QString missing = testsupport::scratchDir(QStringLiteral("plugins"))
                                + QStringLiteral("/no-such-plugin-dir");
        QDir(missing).removeRecursively();
        QVERIFY2(!QDir(missing).exists(), qPrintable(missing));

        PluginManager manager;
        QStringList errors;
        QCOMPARE(manager.loadDirectory(missing, &errors), 0);
        QCOMPARE(errors.size(), 1);
        // 错误文本要直接指出原因，而不是一句"失败了"
        QVERIFY2(errors.first().contains(QStringLiteral("插件目录不存在")),
                 qPrintable(errors.first()));
        QVERIFY2(errors.first().contains(missing), qPrintable(errors.first()));
    }

    void unknownIdReturnsNull()
    {
        PluginManager manager;
        QStringList errors;
        const int count = manager.loadDirectory(QStringLiteral(PROTEST_PLUGIN_DIR), &errors);
        QVERIFY2(count == 3,
                 qPrintable(loadFailureMessage(QStringLiteral("加载插件失败"), count, errors)));

        // 已知的能查到（先证明索引真的建好了），未知的必须返回 nullptr 而不是崩
        QVERIFY2(manager.findItem(QStringLiteral("voltage")) != nullptr, qPrintable(pluginDirHint()));
        QVERIFY2(manager.findItem(QStringLiteral("does_not_exist")) == nullptr,
                 qPrintable(QStringLiteral("未知 id 竟然查到了对象：%1")
                                .arg(QStringLiteral("does_not_exist"))));
    }
};

QTEST_GUILESS_MAIN(TestPlugins)
#include "test_plugins.moc"
