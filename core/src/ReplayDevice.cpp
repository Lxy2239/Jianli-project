#include "core/ReplayDevice.h"

namespace core {

ReplayDevice::ReplayDevice(QString name, QString traceFile, bool strict, int delayMs)
    : m_name(std::move(name))
    , m_traceFile(std::move(traceFile))
    , m_strict(strict)
    , m_delayMs(delayMs)
{
}

QString ReplayDevice::name() const
{
    return m_name;
}

bool ReplayDevice::open(QString* error)
{
    if (m_traceFile.isEmpty()) {
        if (error)
            *error = QStringLiteral("[replay] 设备 %1 未指定轨迹文件").arg(m_name);
        return false;
    }

    m_records = trace::loadRecords(m_traceFile, error);
    if (m_records.isEmpty()) {
        if (error && error->isEmpty())   // 别覆盖 loadRecords 带行号的错误
            *error = QStringLiteral("[replay] 轨迹文件为空: %1").arg(m_traceFile);
        return false;
    }

    m_cursor = 0;
    m_open = true;
    qInfo().noquote() << QStringLiteral("[replay] 设备 %1 载入 %2 条轨迹记录：%3")
                             .arg(m_name)
                             .arg(m_records.size())
                             .arg(m_traceFile);
    return true;
}

void ReplayDevice::close()
{
    m_open = false;
}

bool ReplayDevice::isOpen() const
{
    return m_open;
}
int ReplayDevice::findRequest(const QString& command, QString* error) const
{
    for (int i = m_cursor; i < m_records.size(); ++i) {
        const trace::Entry& e = m_records.at(i);
        if (e.dir != QLatin1String("req"))
            continue;
        if (e.device != m_name)      // 同一个文件里可能有多台设备
            continue;

        if (e.cmd == command)
            return i;

        if (m_strict) {
            if (error)
                *error = QStringLiteral("[replay] 严格模式序列不匹配：轨迹期望命令 '%1'，实际请求 '%2'")
                             .arg(e.cmd, command);
            return -1;
        }
    }

    if (error)
        *error = QStringLiteral("[replay] 设备 %1 的轨迹已用尽，找不到命令 '%2'")
                     .arg(m_name, command);
    return -1;
}
QVariant ReplayDevice::query(const QString& command, int timeoutMs, QString* error)
{
    Q_UNUSED(timeoutMs);    // 回放不重演时间，只重演数据（要节奏用 delayMs）
    if (!m_open) {
        if (error)
            *error = QStringLiteral("[replay] 设备 %1 未打开").arg(m_name);
        return {};
    }
    if (m_delayMs > 0 && !sleepInterruptible(m_delayMs)) {
        if (error)
            *error = QStringLiteral("已取消");
        return {};
    }

    const int reqIndex = findRequest(command, error);
    if (reqIndex < 0)
        return {};

    // 请求之后、下一条请求之前的第一条应答
    int respIndex = -1;
    for (int j = reqIndex + 1; j < m_records.size(); ++j) {
        const trace::Entry& e = m_records.at(j);
        if (e.dir == QLatin1String("req"))
            break;
        if (e.dir == QLatin1String("resp") && e.device == m_name) {
            respIndex = j;
            break;
        }
    }

    if (respIndex < 0) {
        if (error)
            *error = QStringLiteral("[replay] 轨迹损坏：命令 '%1' 之后没有应答").arg(command);
        return {};
    }

    m_cursor = respIndex + 1;
    const trace::Entry& resp = m_records.at(respIndex);

    if (!resp.ok) {
        // 现场那次就是失败的：把当时的错误原文还给调用方
        if (error)
            *error = resp.error.isEmpty()
                         ? QStringLiteral("[replay] 该次请求在录制时即为失败")
                         : resp.error;
        return {};
    }
    return resp.value;
}
bool ReplayDevice::write(const QString& command, QString* error)
{
    if (!m_open) {
        if (error)
            *error = QStringLiteral("[replay] 设备 %1 未打开").arg(m_name);
        return false;
    }

    // 纯写命令：只消耗掉对应的请求，不需要应答
    const int reqIndex = findRequest(command, error);
    if (reqIndex < 0)
        return false;
    m_cursor = reqIndex + 1;
    return true;
}

int ReplayDevice::remainingRequests() const
{
    int n = 0;
    for (int i = m_cursor; i < m_records.size(); ++i)
        if (m_records.at(i).dir == QLatin1String("req"))
            ++n;
    return n;
}

} // namespace core
