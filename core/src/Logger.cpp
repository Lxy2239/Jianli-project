#include "core/Logger.h"

#include <QDateTime>
#include <QDir>
#include <QMutexLocker>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace core {

namespace {

Logger* g_logger = nullptr;   ///< 消息处理器里要用的裸指针（C 风格回调拿不到 this）
bool g_installed = false;

const char* levelName(QtMsgType type)
{
    switch (type) {
    case QtDebugMsg:    return "DEBUG";
    case QtInfoMsg:     return "INFO ";
    case QtWarningMsg:  return "WARN ";
    case QtCriticalMsg: return "ERROR";
    case QtFatalMsg:    return "FATAL";
    }
    return "?????";
}

void messageHandler(QtMsgType type, const QMessageLogContext& context, const QString& msg)
{
    const QString ts = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz"));
    QString line = QStringLiteral("%1 [%2] %3")
                       .arg(ts, QString::fromLatin1(levelName(type)), msg);

    if (context.file && qstrcmp(context.file, "") != 0) {
        const char* base = std::strrchr(context.file, '/');
        const char* base2 = std::strrchr(context.file, '\\');
        if (base2 && (!base || base2 > base))
            base = base2;
        line += QStringLiteral("  (%1:%2)")
                    .arg(QString::fromUtf8(base ? base + 1 : context.file))
                    .arg(context.line);
    }

    if (g_logger)
        g_logger->writeLine(line);

    // 控制台也留一份，方便 CI 里看
    std::fputs(qPrintable(line + QLatin1Char('\n')), stderr);

    if (type == QtFatalMsg)
        std::abort();
}

} // namespace

Logger& Logger::instance()
{
    static Logger inst;
    return inst;
}

bool Logger::install(const QString& logDir, QString* error)
{
    Logger& logger = instance();
    g_logger = &logger;

    QDir dir(logDir);
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        if (error)
            *error = QStringLiteral("无法创建日志目录: %1").arg(logDir);
        return false;
    }

    const QString fileName =
        QStringLiteral("protest-%1.log")
            .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd")));

    logger.m_mutex.lock();
    logger.m_path = dir.filePath(fileName);
    logger.m_file.setFileName(logger.m_path);
    const bool opened = logger.m_file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text);
    logger.m_mutex.unlock();

    if (!opened) {
        if (error)
            *error = QStringLiteral("无法打开日志文件: %1").arg(logger.m_path);
        return false;
    }

    if (!g_installed) {
        qInstallMessageHandler(messageHandler);
        g_installed = true;
    }
    return true;
}

void Logger::uninstall()
{
    if (g_installed) {
        qInstallMessageHandler(nullptr);
        g_installed = false;
    }
    Logger& logger = instance();
    QMutexLocker locker(&logger.m_mutex);
    if (logger.m_file.isOpen())
        logger.m_file.close();
}

QString Logger::currentLogFile()
{
    QMutexLocker locker(&instance().m_mutex);
    return instance().m_path;
}

void Logger::writeLine(const QString& line)
{
    {
        QMutexLocker locker(&m_mutex);
        if (m_file.isOpen()) {
            m_file.write(line.toUtf8());
            m_file.write("\n");
            m_file.flush();
        }
    }
    // 跨线程安全：连接方式为 Auto，UI 侧收到时自动排队到主线程
    emit messageLogged(line);
}

} // namespace core
