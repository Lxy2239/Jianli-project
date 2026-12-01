#pragma once

#include <QObject>
#include <QHash>
#include <QList>
#include <QStringList>

#include "core/Export.h"
#include "core/ITestItem.h"

class QPluginLoader;

namespace core {

/// 插件管理器：扫描目录、加载、校验、按 id 建索引。
/// 它实现 IItemProvider，于是引擎只认识接口，单元测试可以塞假实现。
class PROTEST_CORE_EXPORT PluginManager : public QObject, public IItemProvider
{
    Q_OBJECT
public:
    explicit PluginManager(QObject* parent = nullptr);
    ~PluginManager() override;

    /// 返回成功加载的插件数量；errors 收集失败原因
    int loadDirectory(const QString& dirPath, QStringList* errors = nullptr);

    ITestItem* findItem(const QString& id) override;
    QStringList availableIds() const;
    int count() const;

signals:
    void pluginLoaded(const QString& id, const QString& path);
    void pluginRejected(const QString& path, const QString& reason);

private:
    struct Loaded {
        QPluginLoader* loader = nullptr;
        ITestItem* item = nullptr;
        QString path;
    };

    QList<Loaded> m_loaded;
    QHash<QString, ITestItem*> m_index;
};

} // namespace core