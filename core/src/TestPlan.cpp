#include "core/TestPlan.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSet>

namespace core {

bool fail(QString* error, const QString& message)
{
    if (error)
        *error = message;
    return false;
}

QJsonObject itemToJson(const ItemSpec& item)
{
    QJsonObject o;
    o.insert(QStringLiteral("id"), item.id);
    o.insert(QStringLiteral("plugin"), item.plugin);
    o.insert(QStringLiteral("enabled"), item.enabled);
    o.insert(QStringLiteral("timeoutMs"), item.timeoutMs);
    o.insert(QStringLiteral("params"), QJsonObject::fromVariantMap(item.params));
    return o;
}

QJsonObject deviceToJson(const DeviceSpec& dev)
{
    QJsonObject o;
    o.insert(QStringLiteral("name"), dev.name);
    o.insert(QStringLiteral("driver"), dev.driver);
    o.insert(QStringLiteral("params"), QJsonObject::fromVariantMap(dev.params));
    return o;
}
bool TestPlanLoader::loadFromFile(const QString& path, TestPlan* out, QString* error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return fail(error, QStringLiteral("无法打开测试计划: %1").arg(path));
    }
    const QByteArray data = f.readAll();
    f.close();
    return loadFromJson(data, out, error, QFileInfo(path).absolutePath());
}
bool TestPlanLoader::loadFromJson(const QByteArray& json, TestPlan* out, QString* error,
                                 const QString& baseDir)
{
    if (!out)
        return fail(error, QStringLiteral("输出参数为空"));

    QJsonParseError pe{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &pe);
    if (pe.error != QJsonParseError::NoError) {
        return fail(error, QStringLiteral("JSON 语法错误(偏移 %1): %2")
                               .arg(pe.offset)
                               .arg(pe.errorString()));
    }
    if (!doc.isObject())                                    // [1] 根必须是对象
        return fail(error, QStringLiteral("测试计划根节点必须是对象"));

    const QJsonObject root = doc.object();

    TestPlan plan;
    plan.planId = root.value(QStringLiteral("planId")).toString().trimmed();
    plan.version = root.value(QStringLiteral("version")).toString(QStringLiteral("0.0.0"));
    plan.operatorName = root.value(QStringLiteral("operator")).toString();

    if (plan.planId.isEmpty())                              // [2] planId 必填
        return fail(error, QStringLiteral("测试计划缺少 planId"));

    // ---- 设备 ----
    QSet<QString> seenDevices;
    const QJsonArray devArray = root.value(QStringLiteral("devices")).toArray();
    for (const QJsonValue& v : devArray) {
        if (!v.isObject())                                  // [3] 元素必须是对象
            return fail(error, QStringLiteral("devices 数组元素必须是对象"));
        const QJsonObject o = v.toObject();

        DeviceSpec dev;
        dev.name = o.value(QStringLiteral("name")).toString().trimmed();
        dev.driver = o.value(QStringLiteral("driver")).toString().trimmed();
        dev.params = o.value(QStringLiteral("params")).toObject().toVariantMap();

        if (dev.name.isEmpty() || dev.driver.isEmpty())     // [4] name/driver 必填
            return fail(error, QStringLiteral("每个设备必须同时提供 name 与 driver"));
        if (seenDevices.contains(dev.name))                 // [5] 名字不得重复
            return fail(error, QStringLiteral("设备名重复: %1").arg(dev.name));
        seenDevices.insert(dev.name);

        // 相对路径：按计划文件所在目录解析（见 4.2）
        const QString traceRel = dev.params.value(QStringLiteral("file")).toString();
        if (!traceRel.isEmpty()) {
            if (!baseDir.isEmpty() && QFileInfo(traceRel).isRelative())
                dev.traceFile = QDir(baseDir).absoluteFilePath(traceRel);
            else
                dev.traceFile = traceRel;
        }
        plan.devices.append(dev);
    }

    // ---- 测试项 ----
    QSet<QString> seenItems;
    const QJsonArray itemArray = root.value(QStringLiteral("items")).toArray();
    for (const QJsonValue& v : itemArray) {
        if (!v.isObject())
            return fail(error, QStringLiteral("items 数组元素必须是对象"));
        const QJsonObject o = v.toObject();

        ItemSpec item;
        item.id = o.value(QStringLiteral("id")).toString().trimmed();
        item.plugin = o.value(QStringLiteral("plugin")).toString().trimmed();
        item.enabled = o.value(QStringLiteral("enabled")).toBool(true);
        item.timeoutMs = o.value(QStringLiteral("timeoutMs")).toInt(5000);
        item.params = o.value(QStringLiteral("params")).toObject().toVariantMap();

        if (item.id.isEmpty())                              // [6] id 必填
            return fail(error, QStringLiteral("测试项缺少 id"));
        if (item.plugin.isEmpty())                          // [6] plugin 必填
            return fail(error, QStringLiteral("测试项 %1 缺少 plugin").arg(item.id));
        if (item.timeoutMs <= 0)                            // [7] 超时必须为正
            return fail(error, QStringLiteral("测试项 %1 的 timeoutMs 必须大于 0").arg(item.id));
        if (seenItems.contains(item.id))                    // [8] id 不得重复
            return fail(error, QStringLiteral("测试项 id 重复: %1").arg(item.id));
        seenItems.insert(item.id);

        plan.items.append(item);
    }

    if (plan.items.isEmpty())                               // [9] 不能空计划
        return fail(error, QStringLiteral("测试计划至少要有一个测试项"));

    *out = plan;
    return true;
}
QByteArray TestPlanLoader::saveToJson(const TestPlan& plan)
{
    QJsonObject root;
    root.insert(QStringLiteral("planId"), plan.planId);
    root.insert(QStringLiteral("version"), plan.version);
    if (!plan.operatorName.isEmpty())
        root.insert(QStringLiteral("operator"), plan.operatorName);

    QJsonArray devices;
    for (const DeviceSpec& d : plan.devices)
        devices.append(deviceToJson(d));
    root.insert(QStringLiteral("devices"), devices);

    QJsonArray items;
    for (const ItemSpec& i : plan.items)
        items.append(itemToJson(i));
    root.insert(QStringLiteral("items"), items);

    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}
};// namespace