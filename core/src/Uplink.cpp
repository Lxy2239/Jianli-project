#include<core/Uplink.h>
#include<core/Storage.h>
#include<QDateTime>
#include<QJsonDocument>
#include<QNetworkReply>
#include<QNetworkRequest>
#include<QSqlError>
#include<QSqlQuery>
#include<QVariant>
#include<algorithm>

namespace core {

HttpMesTransport::HttpMesTransport(const QUrl& endpoint, QObject* parent)
    : IMesTransport(parent)
    , m_endpoint(endpoint)
{
}

void HttpMesTransport::post(const QJsonObject& payload)
{
    QNetworkRequest request(m_endpoint);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setTransferTimeout(5000);

    QNetworkReply* reply =
        m_net.post(request, QJsonDocument(payload).toJson(QJsonDocument::Compact));

    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const bool ok = reply->error() == QNetworkReply::NoError;
        const QString err = ok ? QString()
                               : QStringLiteral("%1 (HTTP %2)")
                                     .arg(reply->errorString())
                                     .arg(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt());
        reply->deleteLater();
        emit completed(ok, err);
    });
}

UplinkQueue::UplinkQueue(IMesTransport* transport, QObject* parent)
    : QObject(parent)
    , m_transport(transport)
{
    if (m_transport) {
        connect(m_transport, &IMesTransport::completed,
                this, &UplinkQueue::onTransportCompleted);
    }
    connect(&m_timer, &QTimer::timeout, this, &UplinkQueue::flushNow);
    refreshPending();
}

void UplinkQueue::start(int intervalMs)
{
    m_timer.start(std::max(200, intervalMs));
    flushNow();
}

void UplinkQueue::stop()
{
    m_timer.stop();
}

void UplinkQueue::setRetryBackoff(int baseDelayMs, int maxDelayMs)
{
    m_baseDelayMs = std::max(1, baseDelayMs);
    m_maxDelayMs = std::max(m_baseDelayMs, maxDelayMs);
}

bool UplinkQueue::enqueue(const QJsonObject& payload, QString* error)
{
    QSqlDatabase db = Storage::threadConnection();
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "INSERT INTO uplink(payload, created_at, attempts, next_attempt_at, state) "
        "VALUES(?, ?, 0, ?, 'pending')"));
    q.addBindValue(QString::fromUtf8(QJsonDocument(payload).toJson(QJsonDocument::Compact)));
    q.addBindValue(QDateTime::currentMSecsSinceEpoch());
    q.addBindValue(0);

    if (!q.exec()) {
        if (error)
            *error = QStringLiteral("上报入队失败: %1").arg(q.lastError().text());
        return false;
    }

    refreshPending();
    // 刚入队时若正好空闲，立刻尝试一次
    if (isStarted())
        QTimer::singleShot(0, this, &UplinkQueue::flushNow);
    return true;
}

int UplinkQueue::pendingCount(QString* error) const
{
    QSqlDatabase db = Storage::threadConnection();
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT COUNT(*) FROM uplink WHERE state='pending'"));
    if (!q.exec() || !q.next()) {
        if (error)
            *error = QStringLiteral("统计待上报失败: %1").arg(q.lastError().text());
        return 0;
    }
    return q.value(0).toInt();
}

void UplinkQueue::refreshPending()
{
    m_stats.pending = pendingCount();
    m_stats.inFlight = m_inFlight ? 1 : 0;
    emit pendingChanged(m_stats.pending);
}

bool UplinkQueue::takeNextDue(DueRow* out)
{
    QSqlDatabase db = Storage::threadConnection();
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "SELECT id, payload, attempts FROM uplink "
        "WHERE state='pending' AND next_attempt_at <= ? ORDER BY id LIMIT 1"));
    q.addBindValue(QDateTime::currentMSecsSinceEpoch());

    if (!q.exec() || !q.next())
        return false;

    DueRow row;
    row.id = q.value(0).toLongLong();
    row.attempts = q.value(2).toInt();

    const QJsonDocument doc =
        QJsonDocument::fromJson(q.value(1).toString().toUtf8());
    if (!doc.isObject())
        return false;
    row.payload = doc.object();

    if (out)
        *out = row;
    return true;
}

void UplinkQueue::flushNow()
{
    if (!m_transport || m_inFlight)
        return;

    DueRow row;
    if (!takeNextDue(&row)) {
        emit idle(m_stats.lastError);
        return;
    }

    m_inFlight = true;
    m_inFlightId = row.id;
    m_inFlightAttempts = row.attempts;
    m_stats.inFlight = 1;
    emit pendingChanged(m_stats.pending);

    m_transport->post(row.payload);
}

void UplinkQueue::onTransportCompleted(bool ok, const QString& error)
{
    if (!m_inFlight)
        return;

    const qint64 id = m_inFlightId;
    m_inFlight = false;
    m_inFlightId = 0;
    m_stats.inFlight = 0;

    QSqlDatabase db = Storage::threadConnection();

    if (ok) {
        QSqlQuery q(db);
        q.prepare(QStringLiteral("DELETE FROM uplink WHERE id=?"));
        q.addBindValue(id);
        q.exec();

        m_stats.lastError.clear();
        emit sent(id);
        refreshPending();
        // 成功就继续把积压清空（注意不会与失败路径形成紧循环）
        QTimer::singleShot(0, this, &UplinkQueue::flushNow);
        return;
    }

    // 指数退避：默认 1s, 2s, 4s, 8s, 16s, 30s 封顶
    // （基准与上限可配，测试会调小以免依赖真实秒级等待）
    // 注意 shift 用 attempts-1：第一次失败后应等 1s，而不是 2s。
    const int attempts = m_inFlightAttempts + 1;
    const int shift = std::min(attempts - 1, 5);
    const qint64 delayMs = qint64(std::min(m_maxDelayMs, m_baseDelayMs * (1 << shift)));
    const qint64 nextAt = QDateTime::currentMSecsSinceEpoch() + delayMs;

    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "UPDATE uplink SET attempts=?, next_attempt_at=?, last_error=? WHERE id=?"));
    q.addBindValue(attempts);
    q.addBindValue(nextAt);
    q.addBindValue(error);
    q.addBindValue(id);
    q.exec();

    m_stats.lastError = error;
    emit sendFailed(id, error);
    refreshPending();
}

} // namespace core