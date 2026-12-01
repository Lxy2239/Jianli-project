#pragma once

#include <QObject>
#include <QStringList>

#include <atomic>
#include <memory>
#include <vector>

#include "core/Export.h"
#include "core/IDevice.h"
#include "core/Types.h"

namespace core {

class PROTEST_CORE_EXPORT DeviceManager : public QObject
{
    Q_OBJECT
public:
    explicit DeviceManager(QObject* parent = nullptr);
    ~DeviceManager() override;

    bool loadPlan(const TestPlan& plan, QString* error);
    bool openAll(QString* error);
    void closeAll();

    IDevice* device(const QString& name) const;
    QStringList deviceNames() const;

    void setCancelFlag(const std::atomic_bool* flag);

signals:
    void deviceOpened(const QString& name, const QString& driver);
    void deviceFailed(const QString& name, const QString& error);

private:
    IDevice* createDevice(const DeviceSpec& spec, QString* error);

    struct Entry {
        QString name;
        QString driver;
        std::unique_ptr<IDevice> device;
    };
    std::vector<Entry> m_entries;
    bool m_created = false;
};

} // namespace core