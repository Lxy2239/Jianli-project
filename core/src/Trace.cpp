#include "core/Trace.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTextStream>

namespace core {
namespace trace {

QString makeRecordLine(const Entry& entry)
{
    QJsonObject o;
    o.insert(QStringLiteral("t"), double(entry.t));
    o.insert(QStringLiteral("dev"), entry.device);
    o.insert(QStringLiteral("dir"), entry.dir);
    if (!entry.cmd.isEmpty())
        o.insert(QStringLiteral("cmd"), entry.cmd);
    o.insert(QStringLiteral("ok"), entry.ok);
    if (entry.ok && entry.value.isValid() && !entry.value.isNull())
        o.insert(QStringLiteral("val"), QJsonValue::fromVariant(entry.value));
    if (!entry.error.isEmpty())
        o.insert(QStringLiteral("err"), entry.error);
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}
bool parseRecordLine(const QString& line, Entry* out, QString* error)
{
    const QString trimmed = line.trimmed();
    if (trimmed.isEmpty() || trimmed.startsWith(QLatin1Char('#')))
        return false;

    QJsonParseError pe{};
    const QJsonDocument doc = QJsonDocument::fromJson(trimmed.toUtf8(), &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error)
            *error = QStringLiteral("轨迹行解析失败: %1").arg(pe.errorString());
        return false;
    }

    const QJsonObject o = doc.object();
    Entry e;
    e.t = qint64(o.value(QStringLiteral("t")).toDouble(0));
    e.device = o.value(QStringLiteral("dev")).toString();
    e.dir = o.value(QStringLiteral("dir")).toString();
    e.cmd = o.value(QStringLiteral("cmd")).toString();
    e.ok = o.value(QStringLiteral("ok")).toBool(true);
    e.value = o.value(QStringLiteral("val")).toVariant();
    e.error = o.value(QStringLiteral("err")).toString();

    if (e.dir.isEmpty()) {
        if (error)
            *error = QStringLiteral("轨迹行缺少 dir 字段");
        return false;
    }
    if (out)
        *out = e;
    return true;
}
bool appendRecord(const QString& file, const Entry& entry, QString* error)
{
    QFile f(file);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        if (error)
            *error = QStringLiteral("无法写入轨迹文件: %1").arg(file);
        return false;
    }
    f.write(makeRecordLine(entry).toUtf8());
    f.write("\n");
    f.flush();
    return true;
}
QList<Entry> loadRecords(const QString& file, QString* error)
{
    QList<Entry> result;
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (error)
            *error = QStringLiteral("无法读取轨迹文件: %1").arg(file);
        return result;
    }

    int lineNo = 0;
    while (!f.atEnd()) {
        const QString line = QString::fromUtf8(f.readLine());
        ++lineNo;
        Entry e;
        QString err;
        if (!parseRecordLine(line, &e, &err)) {
            // 空行/注释：parseRecordLine 返回 false 但没写 err
            if (line.trimmed().isEmpty() || line.trimmed().startsWith(QLatin1Char('#')))
                continue;
            if (error)
                *error = QStringLiteral("第 %1 行: %2").arg(lineNo).arg(err);
            result.clear();
            return result;
        }
        result.append(e);
    }
    return result;
}

} // namespace trace
} // namespace core