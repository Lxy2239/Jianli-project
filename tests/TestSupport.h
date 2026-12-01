#pragma once

// 测试用临时目录工具。
//
// 为什么不直接用 QTemporaryDir？
//   QTemporaryDir 落在系统临时目录（%TEMP%），在受限环境（CI 沙箱、
//   只读容器、企业终端管控）里经常没有写权限，测试会以"莫名失败"登场。
//   统一把测试产物放到构建目录下，可移植性最好，也方便失败后翻现场。

#include <QCoreApplication>
#include <QDir>
#include <QString>

namespace testsupport {

/// 返回 <构建目录>/test-tmp/<name>，并确保目录存在
inline QString scratchDir(const QString& name)
{
    const QString base = QDir(QCoreApplication::applicationDirPath())
                             .absoluteFilePath(QStringLiteral("test-tmp"));
    const QString path = base + QLatin1Char('/') + name;
    QDir().mkpath(path);
    return path;
}

/// 清空并重建，保证每个用例从干净状态开始
inline QString freshScratchDir(const QString& name)
{
    const QString base = QDir(QCoreApplication::applicationDirPath())
                             .absoluteFilePath(QStringLiteral("test-tmp"));
    const QString path = base + QLatin1Char('/') + name;
    QDir(path).removeRecursively();
    QDir().mkpath(path);
    return path;
}

} // namespace testsupport
