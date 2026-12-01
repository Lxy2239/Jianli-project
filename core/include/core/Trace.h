#pragma once

#include <QString>
#include <QList>
#include <QVariant>

#include "core/Export.h"

namespace core {
namespace trace {

struct Entry {
    qint64 t = 0;
    QString device;
    QString dir;
    QString cmd;
    bool ok = true;
    QVariant value;
    QString error;
};

PROTEST_CORE_EXPORT QString makeRecordLine(const Entry& entry);
PROTEST_CORE_EXPORT bool parseRecordLine(const QString& line, Entry* out, QString* error);

PROTEST_CORE_EXPORT bool appendRecord(const QString& file, const Entry& entry, QString* error);

PROTEST_CORE_EXPORT QList<Entry> loadRecords(const QString& file, QString* error);

} // namespace trace
} // namespace core