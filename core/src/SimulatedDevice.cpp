#include"core/SimulatedDevice.h"
namespace core{
SimulatedDevice::SimulatedDevice(QString name, const QVariantMap& params)
    : m_name(std::move(name))
    , m_params(params)
{
    const QVariantMap values = params.value(QStringLiteral("values")).toMap();
    for (auto it = values.constBegin(); it != values.constEnd(); ++it)
        m_values.insert(it.key(), it.value());
    m_failCommands = params.value(QStringLiteral("failCommands")).toStringList();
    m_baseDelayMs = params.value(QStringLiteral("baseDelayMs"), 5).toInt();
    m_jitterPercent = params.value(QStringLiteral("jitterPercent"), 0.0).toDouble();
    m_faultRate = params.value(QStringLiteral("faultRate"), 0.0).toDouble();

    const quint32 seed = params.value(QStringLiteral("seed"), 42u).toUInt();
    m_rng.seed(seed);
}

bool SimulatedDevice::open(QString* error)
{
    Q_UNUSED(error);//包裹err
    m_open = true;
    qInfo().noquote() << QStringLiteral("[sim] 设备 %1 已打开（%2 条预设应答）")
                             .arg(m_name)
                             .arg(m_values.size());
    return true;
}

bool SimulatedDevice::resolve(const QString& command, QVariant* value, QString* error)
{
    // ① 固定失败优先：配置说这条命令必失败，就不能被 values 盖过去
    if (m_failCommands.contains(command)) {
        if (error)
            *error = QStringLiteral("[sim] 设备 %1 对该命令配置了固定失败: %2")
                         .arg(m_name, command);
        return false;
    }

    // ② 精确匹配
    auto it = m_values.constFind(command);
    if (it == m_values.constEnd()) {
        // ③ 前缀匹配：配置 "MEAS:VOLT?" 也能应答 "MEAS:VOLT? DC"
        for (auto i = m_values.constBegin(); i != m_values.constEnd(); ++i) {
            if (command.startsWith(i.key())) {
                it = i;
                break;
            }
        }
    }

    // ④ 都不中：配置拼错时最有用的那条错误
    if (it == m_values.constEnd()) {
        if (error)
            *error = QStringLiteral("[sim] 设备 %1 不认识命令: %2").arg(m_name, command);
        return false;
    }

    // ⑤ 只对 double 抖动
    QVariant v = it.value();
    if (m_jitterPercent > 0.0 && v.typeId() == QMetaType::Double) {
        const double base = v.toDouble();
        const double factor = 1.0 + (m_rng.generateDouble() * 2.0 - 1.0) * (m_jitterPercent / 100.0);
        v = base * factor;
    }
    if (value)
        *value = v;
    return true;
}
QVariant SimulatedDevice::query(const QString& command, int timeoutMs, QString* error)
{
    // ① 未打开：最便宜、最明确的错误
    if (!m_open) {
        if (error)
            *error = QStringLiteral("[sim] 设备 %1 未打开").arg(m_name);
        return {};
    }

    // ② 应答比超时还慢：像真仪器那样沉默到超时，再报错
    if (m_baseDelayMs > timeoutMs) {
        sleepInterruptible(timeoutMs);   // 故意睡满：不睡，就测不到"等满超时"
        if (error)
            *error = QStringLiteral("[sim] 设备 %1 查询超时(%2ms): %3")
                         .arg(m_name)
                         .arg(timeoutMs)
                         .arg(command);
        return {};
    }

    // ③ 等待，期间可被取消（10ms 一片）
    if (!sleepInterruptible(m_baseDelayMs)) {
        if (error)
            *error = QStringLiteral("已取消");
        return {};
    }

    // ④ 最后一片睡完之后，标志可能刚被置位，再查一次
    if (cancelRequested()) {
        if (error)
            *error = QStringLiteral("已取消");
        return {};
    }

    // ⑤ 随机故障：先花掉时间，再给一个错的应答
    if (m_faultRate > 0.0 && m_rng.generateDouble() < m_faultRate) {
        if (error)
            *error = QStringLiteral("[sim] 设备 %1 注入随机故障（命令 %2）").arg(m_name, command);
        return {};
    }

    QVariant v;
    if (!resolve(command, &v, error))
        return {};
    return v;

}
bool SimulatedDevice::write(const QString& command, QString* error)
{
    if (!m_open) {
        if (error)
            *error = QStringLiteral("[sim] 设备 %1 未打开").arg(m_name);
        return false;
    }
    if (!sleepInterruptible(m_baseDelayMs)) {
        if (error)
            *error = QStringLiteral("已取消");
        return false;
    }
    if (m_failCommands.contains(command)) {
        if (error)
            *error = QStringLiteral("[sim] 设备 %1 拒绝命令: %2").arg(m_name, command);
        return false;
    }
    return true;
}
QString SimulatedDevice::name() const
{
    return m_name;
}

void SimulatedDevice::close()
{
    m_open = false;
}

bool SimulatedDevice::isOpen() const
{
    return m_open;
}
};