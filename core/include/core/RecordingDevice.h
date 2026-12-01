#pragma once

#include <QElapsedTimer>

#include <memory>

#include "core/Export.h"
#include "core/IDevice.h"

namespace core {

class PROTEST_CORE_EXPORT RecordingDevice : public IDevice
{
public:
    RecordingDevice(std::unique_ptr<IDevice> inner, QString traceFile);
    ~RecordingDevice() override;

    QString name() const override;
    bool open(QString* error) override;
    void close() override;
    bool isOpen() const override;
    QVariant query(const QString& command, int timeoutMs, QString* error) override;
    bool write(const QString& command, QString* error) override;

    void setCancelFlag(const std::atomic_bool* flag) override;

private:
    void record(const QString& dir, const QString& command, bool ok,
                const QVariant& value, const QString& error);

    std::unique_ptr<IDevice> m_inner;
    QString m_traceFile;
    QElapsedTimer m_clock;
    bool m_open = false;
};

} // namespace core