#pragma once

#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <QUrl>

#include "core/Export.h"

namespace core {

/// 上报通道抽象。
/// 抽出这层接口，测试里就能塞一个"前两次必失败"的假通道，
/// 不依赖网络也能验证重试与补传逻辑。
class PROTEST_CORE_EXPORT IMesTransport : public QObject
{
    Q_OBJECT
public:
    explicit IMesTransport(QObject* parent = nullptr) : QObject(parent) {}
    ~IMesTransport() override = default;

    /// 异步发送；完成后必须 emit completed(ok, error)
    virtual void post(const QJsonObject& payload) = 0;

signals:
    void completed(bool ok, const QString& error);
};

/// 真实实现：HTTP POST JSON 到 MES 接口，5 秒超时
class PROTEST_CORE_EXPORT HttpMesTransport : public IMesTransport
{
    Q_OBJECT
public:
    explicit HttpMesTransport(const QUrl& endpoint, QObject* parent = nullptr);

    QUrl endpoint() const { return m_endpoint; }
    void post(const QJsonObject& payload) override;

private:
    QUrl m_endpoint;
    QNetworkAccessManager m_net;
};

/// 断网续传队列。
///
/// 设计要点：
///   · 每条待上报记录先落 SQLite（uplink 表），断电也不丢；
///   · 同一时刻只允许一个请求在飞，避免把对端打挂；
///   · 失败按 attempts 指数退避（1s→2s→4s… 上限 30s）；
///   · 恢复后自动补传，顺序按 id；
///   · 全部由 UI 线程的 QTimer 驱动，HTTP 本身是异步的，不需要额外线程。
class PROTEST_CORE_EXPORT UplinkQueue : public QObject
{
    Q_OBJECT
public:
    struct Stats {
        int pending = 0;
        int inFlight = 0;
        QString lastError;
    };

    explicit UplinkQueue(IMesTransport* transport, QObject* parent = nullptr);

    /// 落库，立即返回；真正发送由定时器/主动 flush 驱动
    bool enqueue(const QJsonObject& payload, QString* error = nullptr);

    int pendingCount(QString* error = nullptr) const;
    Stats stats() const { return m_stats; }

    void start(int intervalMs = 2000);
    void stop();
    bool isStarted() const { return m_timer.isActive(); }

    /// 调整退避策略。生产默认 1000ms 起步、30s 封顶；
    /// 测试里会调小，避免用例依赖真实秒级等待（否则在负载高的 CI 上会偶发超时）。
    void setRetryBackoff(int baseDelayMs, int maxDelayMs);

public slots:
    void flushNow();

signals:
    void pendingChanged(int pending);
    void sent(qint64 id);
    void sendFailed(qint64 id, const QString& error);
    void idle(const QString& lastError);

private:
    struct DueRow {
        qint64 id = 0;
        QJsonObject payload;
        int attempts = 0;
    };

    bool takeNextDue(DueRow* out);
    void onTransportCompleted(bool ok, const QString& error);
    void refreshPending();

    IMesTransport* m_transport = nullptr;
    QTimer m_timer;
    bool m_inFlight = false;
    qint64 m_inFlightId = 0;
    int m_inFlightAttempts = 0;
    int m_baseDelayMs = 1000;
    int m_maxDelayMs = 30000;
    Stats m_stats;
};

} // namespace core