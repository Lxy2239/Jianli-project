#pragma once

#include <QList>
#include <QMainWindow>
#include <QModelIndex>
#include <QUrl>

#include "core/Types.h"

class QCloseEvent;
class QComboBox; class QLabel; class QLineEdit; class QPlainTextEdit;
class QProgressBar; class QPushButton; class QTableView; class QThread;
class HistoryTableModel; class RunTableModel;

namespace core {
class DeviceManager; class HttpMesTransport; class PluginManager;
class TestEngine; class UplinkQueue;
}

/// 主窗口：纯代码装配界面，不依赖 .ui 文件。
///
/// 只负责"把 core 的能力摆到屏幕上"：
///   · 计划 / 操作员 / 开始 / 停止  → 工具条
///   · 本轮测试项、历史追溯、上报   → 中央 QSplitter
///   · 引擎跑在工作线程，界面只收信号
class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    MainWindow(QString pluginDir, QString planPath, const QUrl& mesUrl,
               QWidget* parent = nullptr);
    ~MainWindow() override;

protected:
    void closeEvent(QCloseEvent* event) override;

private slots:
    void browsePlan();
    void startRun();
    void stopRun();
    void onItemStarted(int index, const QString& itemId, const QString& displayName);
    void onItemFinished(int index, const core::TestResult& result);
    void onRunFinished(int total, int passed, int failed, qint64 elapsedMs);
    void onLog(const QString& line);
    void refreshHistory();
    void firstPage();
    void prevPage();
    void nextPage();
    void showRunDetail(const QModelIndex& index);
    void flushUplink();
    void onPendingChanged(int pending);

private:
    void buildUi();
    bool loadPlanFile(const QString& path, bool quiet = false);
    void setRunning(bool running);
    void setVerdictBanner(const QString& text, const QString& verdict);

    QString m_pluginDir;
    QString m_planPath;
    QUrl m_mesUrl;

    core::PluginManager* m_plugins = nullptr;
    core::DeviceManager* m_devices = nullptr;
    core::HttpMesTransport* m_transport = nullptr;
    core::UplinkQueue* m_uplink = nullptr;

    core::TestEngine* m_engine = nullptr;   ///< 属于 m_engineThread
    QThread* m_engineThread = nullptr;

    core::TestPlan m_plan;
    qint64 m_runId = -1;
    QString m_currentUnitId;
    QList<core::TestResult> m_results;
    int m_progressDone = 0;
    int m_page = 0;

    QComboBox* m_planCombo = nullptr;   QLineEdit* m_operator = nullptr;
    QPushButton* m_startBtn = nullptr;  QPushButton* m_stopBtn = nullptr;
    QLabel* m_unitLabel = nullptr;      QLabel* m_verdictBanner = nullptr;
    QProgressBar* m_progress = nullptr;
    QTableView* m_runView = nullptr;    QTableView* m_historyView = nullptr;
    QLineEdit* m_filter = nullptr;      QLabel* m_pageLabel = nullptr;
    QPlainTextEdit* m_log = nullptr;
    QLabel* m_pendingLabel = nullptr;   QLabel* m_mesLabel = nullptr;

    RunTableModel* m_runModel = nullptr;
    HistoryTableModel* m_historyModel = nullptr;
};
