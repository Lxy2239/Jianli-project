#pragma once

#include <QObject>
#include <QString>
#include <QMutex>
#include <QFile>

#include "core/Export.h"

namespace core {

/// 全局日志器。
/// 通过 qInstallMessageHandler 接管所有 qDebug/qInfo/qWarning/qCritical，
/// 主程序和每个插件打的日志都会落到同一个文件、并转发给界面。
/// 插件因此**不需要**链接任何日志库，直接 qInfo() 即可。
class PROTEST_CORE_EXPORT Logger : public QObject
{
    Q_OBJECT
public:
    static Logger& instance();

    /// 安装消息处理器。日志文件：<logDir>/protest-yyyyMMdd.log
    static bool install(const QString& logDir, QString* error = nullptr);
    static void uninstall();

    static QString currentLogFile();

    /// 由消息处理器调用（公开是为了让 C 风格回调能访问）
    void writeLine(const QString& line);

signals:
    /// 已格式化好的一行，界面直接追加到 QPlainTextEdit
    void messageLogged(const QString& line);

private:
    Logger() = default;

    QFile m_file;
    QMutex m_mutex;
    QString m_path;
};

} // namespace core