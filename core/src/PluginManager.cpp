#include "core/PluginManager.h"

#include <QDir>
#include <QJsonObject>
#include <QLibrary>
#include <QPluginLoader>

namespace core {

PluginManager::PluginManager(QObject* parent)
    : QObject(parent)
{
}

PluginManager::~PluginManager()
{
    // 不 unload：进程退出时统一释放，避免插件对象在析构顺序上踩坑。
    // 注意这里删的是 QPluginLoader 本身（它持有插件实例），不是 Loaded 结构体。
    for (const Loaded& entry : m_loaded)
        delete entry.loader;
    m_loaded.clear();
    m_index.clear();
}

int PluginManager::loadDirectory(const QString& dirPath, QStringList* errors)
{
    QDir dir(dirPath);
    if (!dir.exists()) {
        const QString msg = QStringLiteral("插件目录不存在: %1").arg(dirPath);
        if (errors)
            errors->append(msg);
        emit pluginRejected(dirPath, msg);
        return 0;
    }

    int loadedCount = 0;
    const QFileInfoList files = dir.entryInfoList(QDir::Files | QDir::NoDotAndDotDot);
    for (const QFileInfo& fi : files) {
        if (!QLibrary::isLibrary(fi.absoluteFilePath()))//如果不在库中
            continue;

        auto* loader = new QPluginLoader(fi.absoluteFilePath());
        const QJsonObject meta = loader->metaData();
        const QString iid = meta.value(QStringLiteral("IID")).toString();

        if (iid != QLatin1String(ProTest_ITestItem_iid)) {
            const QString msg = QStringLiteral("IID 不匹配（%1），跳过: %2")
                                    .arg(iid.isEmpty() ? QStringLiteral("无") : iid,
                                         fi.fileName());
            if (errors)
                errors->append(msg);
            emit pluginRejected(fi.absoluteFilePath(), msg);
            delete loader;
            continue;
        }

        QObject* instance = loader->instance();
        if (!instance) {
            const QString msg = QStringLiteral("加载失败 %1: %2")
                                    .arg(fi.fileName(), loader->errorString());
            if (errors)
                errors->append(msg);
            emit pluginRejected(fi.absoluteFilePath(), msg);
            delete loader;
            continue;
        }

        auto* item = qobject_cast<ITestItem*>(instance);
        if (!item) {
            const QString msg = QStringLiteral("对象未实现 ITestItem: %1").arg(fi.fileName());
            if (errors)
                errors->append(msg);
            emit pluginRejected(fi.absoluteFilePath(), msg);
            delete loader;
            continue;
        }

        const QString id = item->id();
        if (m_index.contains(id)) {
            const QString msg = QStringLiteral("插件 id 重复 '%1'，已忽略 %2").arg(id, fi.fileName());
            if (errors)
                errors->append(msg);
            emit pluginRejected(fi.absoluteFilePath(), msg);
            delete loader;
            continue;
        }

        Loaded entry;
        entry.loader = loader;
        entry.item = item;
        entry.path = fi.absoluteFilePath();
        m_loaded.append(entry);
        m_index.insert(id, item);
        ++loadedCount;

        qInfo().noquote() << QStringLiteral("[plugin] 已加载 %1 (%2) ← %3")
                                 .arg(id, item->displayName(), fi.fileName());
        emit pluginLoaded(id, entry.path);
    }

    return loadedCount;
}

ITestItem* PluginManager::findItem(const QString& id)
{
    return m_index.value(id, nullptr);
}

QStringList PluginManager::availableIds() const
{
    QStringList ids = m_index.keys();
    ids.sort();
    return ids;
}

int PluginManager::count() const
{
    return m_index.size();
}

} // namespace core