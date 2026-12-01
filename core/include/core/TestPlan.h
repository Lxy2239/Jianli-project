#pragma once

#include <QByteArray>
#include <QString>

#include "core/Export.h"
#include "core/Types.h"

namespace core {

class PROTEST_CORE_EXPORT TestPlanLoader
{
public:
    static bool loadFromFile(const QString& path, TestPlan* out, QString* error);

    static bool loadFromJson(const QByteArray& json, TestPlan* out, QString* error,
                             const QString& baseDir = QString());

    static QByteArray saveToJson(const TestPlan& plan);
};

} // namespace core