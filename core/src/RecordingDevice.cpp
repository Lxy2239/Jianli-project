#include "core/RecordingDevice.h"

#include "core/Trace.h"

namespace core {

RecordingDevice::RecordingDevice(std::unique_ptr<IDevice> inner, QString traceFile)
    : m_inner(std::move(inner))
    , m_traceFile(std::move(traceFile))
{
}

RecordingDevice::~RecordingDevice()
{
    close();
}

QString RecordingDevice::name() const
{
    return m_inner ? m_inner->name() : QStringLiteral("<null>");
}

bool RecordingDevice::open(QString* error)
{
    if (!m_inner) {
        if (error)
            *error = QStringLiteral("[rec] 没有可包裹的设备");
        return false;
    }
    if (m_traceFile.isEmpty()) {
        if (error)
            *error = QStringLiteral("[rec] 未指定轨迹文件");
        return false;
    }
    if (!m_inner->open(error))
        return false;

    m_clock.start();
    m_open = true;
    qInfo().noquote() << QStringLiteral("[rec] 设备 %1 开始录制 → %2").arg(name(), m_traceFile);
    return true;
}

void RecordingDevice::close()
{
    if (m_inner)
        m_inner->close();
    m_open = false;
}

bool RecordingDevice::isOpen() const
{
    return m_open && m_inner && m_inner->isOpen();
}
void RecordingDevice::record(const QString& dir, const QString& command, bool ok,
                             const QVariant& value, const QString& error)
{
    trace::Entry e;
    e.t = m_clock.isValid() ? m_clock.elapsed() : 0;
    e.device = name();
    e.dir = dir;
    e.cmd = command;
    e.ok = ok;
    e.value = value;
    e.error = error;

    QString err;
    // 录制失败不能影响测试本身：只告警，不返回错误
    if (!trace::appendRecord(m_traceFile, e, &err))
        qWarning().noquote() << QStringLiteral("[rec] 轨迹写入失败: %1").arg(err);
}
QVariant RecordingDevice::query(const QString& command, int timeoutMs, QString* error)
{
    if (!isOpen()) {
        if (error)
            *error = QStringLiteral("[rec] 设备未打开");
        return {};
    }

    record(QStringLiteral("req"), command, true, {}, {});   // 先记请求：即使后面崩了，也知道发过什么

    QString localError;
    const QVariant value = m_inner->query(command, timeoutMs, &localError);

    if (!localError.isEmpty()) {
        if (error)
            *error = localError;
        record(QStringLiteral("resp"), command, false, {}, localError);  // 失败也录，这是复现的关键
        return {};
    }

    record(QStringLiteral("resp"), command, true, value, {});
    return value;
}
bool RecordingDevice::write(const QString& command, QString* error)
{
    if (!isOpen()) {
        if (error)
            *error = QStringLiteral("[rec] 设备未打开");
        return false;
    }

    record(QStringLiteral("req"), command, true, {}, {});

    QString localError;
    const bool ok = m_inner->write(command, &localError);
    if (!ok) {
        if (error)
            *error = localError;
        record(QStringLiteral("resp"), command, false, {}, localError);
        return false;
    }

    record(QStringLiteral("resp"), command, true, {}, {});
    return true;
}

void RecordingDevice::setCancelFlag(const std::atomic_bool* flag)
{
    IDevice::setCancelFlag(flag);
    if (m_inner)
        m_inner->setCancelFlag(flag);    // 不转发 = 取消传不进去
}

} // namespace core