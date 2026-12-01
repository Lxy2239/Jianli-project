#include "core/Types.h"
namespace core{
void registerMetaTypes()
{
    static bool done = false;
    if (done)
        return;
    done = true;
    qRegisterMetaType<core::TestResult>("core::TestResult");
    qRegisterMetaType<core::Verdict>("core::Verdict");
}

QString verdictToString(Verdict v)
{
    switch (v) {
    case Verdict::Pass:    return QStringLiteral("PASS");
    case Verdict::Fail:    return QStringLiteral("FAIL");
    case Verdict::Error:   return QStringLiteral("ERROR");
    case Verdict::Skipped: return QStringLiteral("SKIP");
    }
    return QStringLiteral("UNKNOWN");
}
Verdict verdictFromString(const QString& s, bool* ok)
{
    const QString v = s.trimmed().toUpper();//去空格，小写转大写
    if (ok)
        *ok = true;
    if (v == QLatin1String("PASS") || v == QLatin1String("OK"))
        return Verdict::Pass;
    if (v == QLatin1String("FAIL") || v == QLatin1String("NG"))
        return Verdict::Fail;
    if (v == QLatin1String("ERROR") || v == QLatin1String("ERR"))
        return Verdict::Error;
    if (v == QLatin1String("SKIP") || v == QLatin1String("SKIPPED"))
        return Verdict::Skipped;
    if (ok)
        *ok = false;
    return Verdict::Fail;
}

TestResult TestResult::makePass(const QString& itemId, qint64 elapsedMs)
{
    TestResult r;
    r.itemId = itemId;
    r.verdict = Verdict::Pass;
    r.elapsedMs = elapsedMs;
    return r;
}

TestResult TestResult::makeFail(const QString& itemId, const QString& message, qint64 elapsedMs)
{
    TestResult r;
    r.itemId = itemId;
    r.verdict = Verdict::Fail;
    r.message = message;
    r.elapsedMs = elapsedMs;
    return r;
}

TestResult TestResult::makeError(const QString& itemId, const QString& message, qint64 elapsedMs)
{
    TestResult r;
    r.itemId = itemId;
    r.verdict = Verdict::Error;
    r.message = message;
    r.elapsedMs = elapsedMs;
    return r;
}

TestResult TestResult::makeSkipped(const QString& itemId, const QString& message)
{
    TestResult r;
    r.itemId = itemId;
    r.verdict = Verdict::Skipped;
    r.message = message;
    return r;
}
};
// 1.3 阶段的最小可编译单元。
//
// 注意 include 写法：这里用的是 "core/Types.h" 而不是 "Types.h"。
// 因为 core 目标的 include 路径只加到了 core/include 这一层：
//     target_include_directories(core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/core/include)
// 所以磁盘上必须是 core/include/core/Types.h 这种"两层"结构，
// 这样头文件自带 core/ 前缀，不会和系统或第三方库里的 Types.h 撞名。
//
// 后续公共类型、小工具函数的实现都写在这个文件里。
