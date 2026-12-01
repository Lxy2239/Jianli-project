#pragma once

#include "core/Export.h"
#include "core/IDevice.h"
#include "core/Trace.h"

namespace core {

class PROTEST_CORE_EXPORT ReplayDevice : public IDevice
{
public:
    ReplayDevice(QString name, QString traceFile, bool strict, int delayMs = 0);

    QString name() const override;
    bool open(QString* error) override;
    void close() override;
    bool isOpen() const override;
    QVariant query(const QString& command, int timeoutMs, QString* error) override;
    bool write(const QString& command, QString* error) override;

    int remainingRequests() const;

private:
    int findRequest(const QString& command, QString* error) const;

    QString m_name;
    QString m_traceFile;
    bool m_strict = false;
    int m_delayMs = 0;
    bool m_open = false;
    QList<trace::Entry> m_records;
    int m_cursor = 0;
};

} // namespace core