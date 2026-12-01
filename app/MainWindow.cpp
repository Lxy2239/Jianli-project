#include "MainWindow.h"

#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDebug>
#include <QDialog>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSplitter>
#include <QStatusBar>
#include <QTableView>
#include <QTableWidget>
#include <QTabWidget>
#include <QThread>
#include <QToolBar>
#include <QVBoxLayout>
#include <QWidget>

#include <utility>

#include "Models.h"
#include "core/DeviceManager.h"
#include "core/Logger.h"
#include "core/PluginManager.h"
#include "core/Storage.h"
#include "core/TestEngine.h"
#include "core/TestPlan.h"
#include "core/Types.h"
#include "core/Uplink.h"

// 教程里这个宏由 app/CMakeLists.txt 的
//   target_compile_definitions(prot_app PRIVATE PROTEST_APP_VERSION="${PROJECT_VERSION}")
// 注入。当前工程的 app/CMakeLists.txt 还没有这条定义（本次任务不允许改它），
// 所以这里给一个兜底值：CMake 一旦补上定义，下面的 #ifndef 会自动让位。
#ifndef PROTEST_APP_VERSION
#  define PROTEST_APP_VERSION "0.4.0"
#endif

namespace {

constexpr int kPageSize = 20;

} // namespace

MainWindow::MainWindow(QString pluginDir, QString planPath, const QUrl& mesUrl, QWidget* parent)
    : QMainWindow(parent)
    , m_pluginDir(std::move(pluginDir))
    , m_planPath(std::move(planPath))
    , m_mesUrl(mesUrl)
{
    setWindowTitle(QStringLiteral("ProTest 产线测试平台"));
    resize(1180, 780);

    // ---- 1. 界面：后面要往控件里写字、连信号，控件得先存在 ----
    buildUi();

    // ---- 2. 插件：启动即加载，失败不阻断程序，只在日志里说清楚 ----
    m_plugins = new core::PluginManager(this);
    QStringList errors;
    const int loaded = m_plugins->loadDirectory(m_pluginDir, &errors);
    for (const QString& e : errors)
        qWarning().noquote() << QStringLiteral("[plugin] %1").arg(e);
    qInfo().noquote() << QStringLiteral("插件加载完成：%1 个（目录 %2）").arg(loaded).arg(m_pluginDir);

    // ---- 3. 设备：构造是轻量的，开设备要等点了"开始" ----
    m_devices = new core::DeviceManager(this);

    // ---- 4. 上报：HTTP + 断网续传队列 ----
    if (m_mesUrl.isValid() && !m_mesUrl.isEmpty()) {
        m_transport = new core::HttpMesTransport(m_mesUrl, this);
        m_uplink = new core::UplinkQueue(m_transport, this);
        connect(m_uplink, &core::UplinkQueue::pendingChanged,
                this, &MainWindow::onPendingChanged);
        connect(m_uplink, &core::UplinkQueue::sendFailed, this,
                [this](qint64, const QString& error) {
                    qWarning().noquote() << QStringLiteral("[uplink] 上报失败: %1").arg(error);
                });
        connect(m_uplink, &core::UplinkQueue::sent, this, [](qint64 id) {
            qInfo().noquote() << QStringLiteral("[uplink] 已上报记录 #%1").arg(id);
        });
        m_mesLabel->setText(QStringLiteral("MES 地址：%1").arg(m_mesUrl.toString()));
    } else {
        m_mesLabel->setText(QStringLiteral("未配置（结果仅存本地）"));
    }

    // ---- 5. 引擎：搬到工作线程，UI 永不阻塞 ----
    m_engineThread = new QThread(this);
    // 故意不带 this：QObject 有 parent 就无法 moveToThread
    m_engine = new core::TestEngine;
    m_engine->moveToThread(m_engineThread);
    connect(m_engineThread, &QThread::finished, m_engine, &QObject::deleteLater);
    connect(m_engine, &core::TestEngine::itemStarted, this, &MainWindow::onItemStarted);
    connect(m_engine, &core::TestEngine::itemFinished, this, &MainWindow::onItemFinished);
    connect(m_engine, &core::TestEngine::runFinished, this, &MainWindow::onRunFinished);
    m_engineThread->start();

    // 队列自带 QTimer，早启动早补传上次没发完的
    if (m_uplink) {
        m_uplink->start(2000);
        onPendingChanged(m_uplink->pendingCount());
    }

    // ---- 6. 日志：接管 qDebug 家族，直接显示在界面 ----
    connect(&core::Logger::instance(), &core::Logger::messageLogged,
            this, &MainWindow::onLog);

    // ---- 7. 计划 + 历史（需要第 1、2 步都就绪）----
    loadPlanFile(m_planPath, false);
    refreshHistory();
}

MainWindow::~MainWindow()
{
    // 引擎住在 m_engineThread 里：先停线程，靠 ctor 里那条
    //   connect(m_engineThread, &QThread::finished, m_engine, &QObject::deleteLater)
    // 在线程收尾时把引擎删掉（Qt 在 QThread 结束时会把该线程的 DeferredDelete 事件跑完）。
    //
    // 绝对不要在 UI 线程 delete m_engine：那是在"别的线程的对象"上执行析构，
    // 实测直接 SIGSEGV（0xC0000005）。也不要 disconnect 那条连接后再手动删——
    // 双重释放只是把崩溃换成更隐蔽的一种。
    if (m_engineThread) {
        m_engineThread->quit();
        m_engineThread->wait(5000);
    }
    m_engine = nullptr;   // 已被 deleteLater 释放，这里只清指针
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    if (m_engine && m_engine->isRunning()) {
        const auto answer = QMessageBox::question(
            this, QStringLiteral("测试进行中"), QStringLiteral("测试尚未结束，确定退出吗？"));
        if (answer != QMessageBox::Yes) {
            event->ignore();
            return;
        }
        m_engine->cancel();
    }
    event->accept();
}

// ---------------------------------------------------------------- buildUi

void MainWindow::buildUi()
{
    // ---- ① 工具条（计划、操作员、开始、停止）----
    auto* toolbar = addToolBar(QStringLiteral("main"));
    toolbar->setMovable(false);

    toolbar->addWidget(new QLabel(QStringLiteral(" 测试计划 ")));
    m_planCombo = new QComboBox;
    m_planCombo->setMinimumWidth(280);
    m_planCombo->setEditable(true);
    toolbar->addWidget(m_planCombo);

    auto* browse = new QPushButton(QStringLiteral("浏览…"));
    connect(browse, &QPushButton::clicked, this, &MainWindow::browsePlan);
    toolbar->addWidget(browse);

    toolbar->addSeparator();
    toolbar->addWidget(new QLabel(QStringLiteral(" 操作员 ")));
    m_operator = new QLineEdit(QStringLiteral("op-01"));
    m_operator->setFixedWidth(110);
    toolbar->addWidget(m_operator);

    toolbar->addSeparator();
    m_startBtn = new QPushButton(QStringLiteral("▶ 开始测试"));
    m_startBtn->setStyleSheet(QStringLiteral(
        "QPushButton{background:#2e7d32;color:white;font-weight:bold;"
        "padding:6px 16px;border-radius:4px;}"));
    connect(m_startBtn, &QPushButton::clicked, this, &MainWindow::startRun);
    toolbar->addWidget(m_startBtn);

    m_stopBtn = new QPushButton(QStringLiteral("■ 停止"));
    m_stopBtn->setEnabled(false);
    connect(m_stopBtn, &QPushButton::clicked, this, &MainWindow::stopRun);
    toolbar->addWidget(m_stopBtn);

    // ---- ② 结果横幅 + 进度条 ----
    auto* central = new QWidget;
    auto* outer = new QVBoxLayout(central);

    auto* banner = new QHBoxLayout;
    m_unitLabel = new QLabel(QStringLiteral("序列号：—"));
    QFont unitFont = m_unitLabel->font();
    unitFont.setPointSize(unitFont.pointSize() + 2);
    m_unitLabel->setFont(unitFont);
    banner->addWidget(m_unitLabel);
    banner->addStretch();

    m_verdictBanner = new QLabel(QStringLiteral("待测试"));
    m_verdictBanner->setAlignment(Qt::AlignCenter);
    m_verdictBanner->setMinimumWidth(180);
    m_verdictBanner->setStyleSheet(QStringLiteral(
        "QLabel{background:#e0e0e0;color:#424242;font-size:26px;font-weight:bold;"
        "padding:8px 24px;border-radius:6px;}"));
    banner->addWidget(m_verdictBanner);
    outer->addLayout(banner);

    m_progress = new QProgressBar;
    m_progress->setTextVisible(true);
    m_progress->setValue(0);
    outer->addWidget(m_progress);

    // ---- ③ 运行表格 + 下方标签页 ----
    auto* splitter = new QSplitter(Qt::Vertical);

    auto* runBox = new QGroupBox(QStringLiteral("本轮测试项"));
    auto* runLayout = new QVBoxLayout(runBox);
    m_runView = new QTableView;
    m_runModel = new RunTableModel(this);
    m_runView->setModel(m_runModel);
    m_runView->horizontalHeader()->setStretchLastSection(true);
    m_runView->setColumnWidth(RunTableModel::ColSeq, 40);
    m_runView->setColumnWidth(RunTableModel::ColItem, 140);
    m_runView->setColumnWidth(RunTableModel::ColName, 120);
    m_runView->setColumnWidth(RunTableModel::ColVerdict, 80);
    m_runView->setColumnWidth(RunTableModel::ColElapsed, 90);
    m_runView->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_runView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    runLayout->addWidget(m_runView);
    splitter->addWidget(runBox);

    auto* tabs = new QTabWidget;

    // 日志页
    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(3000);
    m_log->setStyleSheet(QStringLiteral("font-family:Consolas,monospace;font-size:12px;"));
    tabs->addTab(m_log, QStringLiteral("日志"));

    // 历史页（查询框 + 分页 + 表格）
    auto* historyPage = new QWidget;
    auto* historyLayout = new QVBoxLayout(historyPage);

    auto* filterRow = new QHBoxLayout;
    filterRow->addWidget(new QLabel(QStringLiteral("按序列号查询：")));
    m_filter = new QLineEdit;
    m_filter->setPlaceholderText(QStringLiteral("留空显示全部"));
    filterRow->addWidget(m_filter, 1);
    auto* queryBtn = new QPushButton(QStringLiteral("查询"));
    // 换了过滤条件还停在第 5 页，会得到一页莫名其妙的结果
    connect(queryBtn, &QPushButton::clicked, this, [this]() { m_page = 0; refreshHistory(); });
    filterRow->addWidget(queryBtn);

    auto* firstBtn = new QPushButton(QStringLiteral("首页"));
    connect(firstBtn, &QPushButton::clicked, this, &MainWindow::firstPage);
    filterRow->addWidget(firstBtn);

    auto* prevBtn = new QPushButton(QStringLiteral("上一页"));
    connect(prevBtn, &QPushButton::clicked, this, &MainWindow::prevPage);
    filterRow->addWidget(prevBtn);

    m_pageLabel = new QLabel(QStringLiteral("第 1/1 页（共 0 条）"));
    m_pageLabel->setMinimumWidth(150);
    m_pageLabel->setAlignment(Qt::AlignCenter);
    filterRow->addWidget(m_pageLabel);

    auto* nextBtn = new QPushButton(QStringLiteral("下一页"));
    connect(nextBtn, &QPushButton::clicked, this, &MainWindow::nextPage);
    filterRow->addWidget(nextBtn);

    historyLayout->addLayout(filterRow);

    m_historyView = new QTableView;
    m_historyModel = new HistoryTableModel(this);
    m_historyView->setModel(m_historyModel);
    m_historyView->horizontalHeader()->setStretchLastSection(true);
    m_historyView->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_historyView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    connect(m_historyView, &QTableView::doubleClicked, this, &MainWindow::showRunDetail);
    historyLayout->addWidget(m_historyView);
    tabs->addTab(historyPage, QStringLiteral("历史追溯"));

    // 上报页
    auto* uplinkPage = new QWidget;
    auto* uplinkLayout = new QVBoxLayout(uplinkPage);

    m_mesLabel = new QLabel(QStringLiteral("MES 地址：—"));
    uplinkLayout->addWidget(m_mesLabel);

    auto* pendingRow = new QHBoxLayout;
    pendingRow->addWidget(new QLabel(QStringLiteral("待上报：")));
    m_pendingLabel = new QLabel(QStringLiteral("0"));
    QFont pendingFont = m_pendingLabel->font();
    pendingFont.setPointSize(pendingFont.pointSize() + 6);
    pendingFont.setBold(true);
    m_pendingLabel->setFont(pendingFont);
    m_pendingLabel->setMinimumWidth(60);
    pendingRow->addWidget(m_pendingLabel);
    pendingRow->addWidget(new QLabel(QStringLiteral("条")));
    pendingRow->addStretch();
    auto* flushBtn = new QPushButton(QStringLiteral("立即上报"));
    connect(flushBtn, &QPushButton::clicked, this, &MainWindow::flushUplink);
    pendingRow->addWidget(flushBtn);
    uplinkLayout->addLayout(pendingRow);
    uplinkLayout->addStretch();
    tabs->addTab(uplinkPage, QStringLiteral("上报"));

    splitter->addWidget(tabs);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 2);
    outer->addWidget(splitter);
    setCentralWidget(central);

    statusBar()->showMessage(QStringLiteral("就绪"));
    // 产线机器上常同时有几个版本的库，出问题第一句话就是"连的是哪个库"
    statusBar()->addPermanentWidget(
        new QLabel(QStringLiteral("数据库：%1 ").arg(core::Storage::databasePath())));
}

// ------------------------------------------------------------ 计划 / 运行

bool MainWindow::loadPlanFile(const QString& path, bool quiet)
{
    core::TestPlan plan;
    QString error;
    if (!core::TestPlanLoader::loadFromFile(path, &plan, &error)) {
        qWarning().noquote() << QStringLiteral("加载测试计划失败：%1").arg(error);
        if (!quiet) {
            QMessageBox::warning(this, QStringLiteral("测试计划无效"),
                                 QStringLiteral("%1\n\n%2").arg(path, error));
        }
        return false;
    }

    m_plan = plan;
    m_planPath = path;
    if (m_planCombo->count() == 0)
        m_planCombo->addItem(path);
    else
        m_planCombo->setEditText(path);

    // 把插件缺失的情况提前暴露给操作员，而不是等到跑测试才报错
    QStringList missing;
    for (const core::ItemSpec& item : m_plan.items) {
        if (!m_plugins->findItem(item.plugin))
            missing << QStringLiteral("%1(需要插件 %2)").arg(item.id, item.plugin);
    }
    if (!missing.isEmpty()) {
        qWarning().noquote() << QStringLiteral("以下测试项缺少插件：%1")
                                    .arg(missing.join(QStringLiteral(", ")));
    }

    qInfo().noquote() << QStringLiteral("已加载计划 %1 v%2（%3 项，%4 个设备）")
                             .arg(m_plan.planId, m_plan.version)
                             .arg(m_plan.items.size()).arg(m_plan.devices.size());
    return true;
}

void MainWindow::browsePlan()
{
    const QString startDir = m_planPath.isEmpty() ? QString()
                                                  : QFileInfo(m_planPath).absolutePath();
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("选择测试计划"), startDir,
        QStringLiteral("测试计划 (*.json);;所有文件 (*)"));
    if (path.isEmpty())
        return;

    if (loadPlanFile(path, false) && m_planCombo->findText(path) < 0)
        m_planCombo->addItem(path);
}

void MainWindow::startRun()
{
    if (!m_plan.isValid()) {
        QMessageBox::warning(this, QStringLiteral("无法开始"),
                             QStringLiteral("请先选择一个有效的测试计划。"));
        return;
    }

    QString error;
    if (!m_devices->loadPlan(m_plan, &error)) {
        QMessageBox::critical(this, QStringLiteral("设备初始化失败"), error);
        return;
    }
    if (!m_devices->openAll(&error)) {
        QMessageBox::critical(this, QStringLiteral("设备打开失败"), error);
        return;
    }

    m_currentUnitId = QStringLiteral("SN-%1").arg(
        QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz")));

    // operatorName 是"这一轮"的属性，不改 m_plan 本身
    core::TestPlan stored = m_plan;
    stored.operatorName = m_operator->text().trimmed();

    core::ResultRepository repo;
    const int itemCount = int(m_plan.items.size());
    m_runId = repo.beginRun(stored, m_currentUnitId,
                            QStringLiteral(PROTEST_APP_VERSION), &error);
    if (m_runId <= 0) {
        QMessageBox::critical(this, QStringLiteral("数据库写入失败"), error);
        return;
    }

    m_runModel->clear();
    m_results.clear();
    m_progressDone = 0;
    m_progress->setRange(0, itemCount);
    m_progress->setValue(0);
    m_unitLabel->setText(QStringLiteral("序列号：%1").arg(m_currentUnitId));
    setVerdictBanner(QStringLiteral("测试中…"), QStringLiteral("RUNNING"));

    // 引擎此刻不在运行，这些 setter 只写普通成员，主线程直接调是安全的
    m_engine->setPlan(stored);
    m_engine->setDeviceManager(m_devices);
    m_engine->setItemProvider(m_plugins);
    m_engine->setUnitId(m_currentUnitId);

    setRunning(true);
    statusBar()->showMessage(QStringLiteral("测试进行中…"));

    // 引擎对象在工作线程，必须走 queued 调用，否则 UI 会白屏几秒
    QMetaObject::invokeMethod(m_engine, "run", Qt::QueuedConnection);
}

void MainWindow::stopRun()
{
    if (m_engine)
        m_engine->cancel();
    statusBar()->showMessage(QStringLiteral("正在停止…（当前项结束后收尾）"));
}

// ------------------------------------------------------------------ 槽

void MainWindow::onItemStarted(int index, const QString& itemId, const QString& displayName)
{
    m_runModel->beginItem(index, itemId, displayName);
    statusBar()->showMessage(QStringLiteral("正在执行：%1").arg(displayName));
}

void MainWindow::onItemFinished(int index, const core::TestResult& result)
{
    m_runModel->endItem(index, result);
    m_results.append(result);
    ++m_progressDone;
    m_progress->setValue(m_progressDone);

    // 每测完一项立刻落库：中途崩溃/断电时，已经测过的项和测量值也留得住
    if (m_runId > 0) {
        core::ResultRepository repo;
        QString error;
        if (!repo.appendItem(m_runId, index, result, &error))
            qWarning().noquote() << QStringLiteral("写入测试明细失败：%1").arg(error);
    }
}

void MainWindow::onRunFinished(int total, int passed, int failed, qint64 elapsedMs)
{
    core::ResultRepository repo;
    QString error;
    repo.endRun(m_runId, total, passed, failed, &error);

    // total > 0 不能省：空计划判 PASS 等于放行一台什么都没测的产品
    const QString verdict = (failed == 0 && total > 0) ? QStringLiteral("PASS")
                                                       : QStringLiteral("FAIL");
    setVerdictBanner(verdict, verdict);
    setRunning(false);
    m_progress->setValue(total);

    qInfo().noquote() << QStringLiteral("本轮结束：%1，共 %2 项，通过 %3，失败 %4，总耗时 %5ms")
                             .arg(verdict).arg(total).arg(passed).arg(failed).arg(elapsedMs);
    statusBar()->showMessage(QStringLiteral("本轮结束：%1（%2/%3 通过，总耗时 %4 ms）")
                                 .arg(verdict).arg(passed).arg(total).arg(elapsedMs));

    // ---- 组装上报报文并落队列（断网也不丢）----
    if (m_uplink) {
        QJsonArray items;
        for (const core::TestResult& r : m_results) {
            QJsonObject o;
            o.insert(QStringLiteral("itemId"), r.itemId);
            o.insert(QStringLiteral("verdict"), core::verdictToString(r.verdict));
            o.insert(QStringLiteral("elapsedMs"), double(r.elapsedMs));
            if (!r.message.isEmpty())
                o.insert(QStringLiteral("message"), r.message);
            items.append(o);
        }

        QJsonObject payload;
        payload.insert(QStringLiteral("unitId"), m_currentUnitId);
        payload.insert(QStringLiteral("planId"), m_plan.planId);
        payload.insert(QStringLiteral("planVersion"), m_plan.version);
        payload.insert(QStringLiteral("operator"), m_operator->text().trimmed());
        payload.insert(QStringLiteral("verdict"), verdict);
        payload.insert(QStringLiteral("total"), total);
        payload.insert(QStringLiteral("passed"), passed);
        payload.insert(QStringLiteral("failed"), failed);
        payload.insert(QStringLiteral("finishedAt"),
                       QDateTime::currentDateTime().toString(Qt::ISODate));
        payload.insert(QStringLiteral("items"), items);

        if (!m_uplink->enqueue(payload, &error))
            qWarning().noquote() << QStringLiteral("上报入队失败：%1").arg(error);
        else
            onPendingChanged(m_uplink->pendingCount());
    }

    m_devices->closeAll();
    refreshHistory();
}

void MainWindow::onLog(const QString& line)
{
    m_log->appendPlainText(line);
}

// ------------------------------------------------------------- 历史 / 上报

void MainWindow::refreshHistory()
{
    core::ResultRepository repo;
    QString error;
    const QString filter = m_filter ? m_filter->text().trimmed() : QString();

    const int total = repo.countRuns(filter, &error);
    const int pages = qMax(1, (total + kPageSize - 1) / kPageSize);
    if (m_page >= pages)
        m_page = pages - 1;
    if (m_page < 0)
        m_page = 0;

    const QList<core::RunRecord> records =
        repo.queryRuns(filter, kPageSize, m_page * kPageSize, &error);

    m_historyModel->setRecords(records);
    m_pageLabel->setText(QStringLiteral("第 %1/%2 页（共 %3 条）")
                             .arg(m_page + 1).arg(pages).arg(total));
}

void MainWindow::firstPage()
{
    m_page = 0;
    refreshHistory();
}

void MainWindow::prevPage()
{
    if (m_page > 0) {
        --m_page;
        refreshHistory();
    }
}

void MainWindow::nextPage()
{
    // 越界由 refreshHistory 兜住
    ++m_page;
    refreshHistory();
}

void MainWindow::showRunDetail(const QModelIndex& index)
{
    const qint64 runId = m_historyModel->runIdAt(index.row());
    if (runId < 0)
        return;

    core::ResultRepository repo;
    QString error;
    const QList<core::ItemRecord> items = repo.queryItems(runId, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("查询失败"), error);
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("测试明细 · 运行 #%1").arg(runId));
    dialog.resize(820, 420);

    auto* layout = new QVBoxLayout(&dialog);
    auto* table = new QTableWidget(int(items.size()), 5, &dialog);
    table->setHorizontalHeaderLabels({QStringLiteral("测试项"), QStringLiteral("结果"),
                                      QStringLiteral("耗时(ms)"), QStringLiteral("测量值"),
                                      QStringLiteral("说明")});
    table->horizontalHeader()->setStretchLastSection(true);
    table->verticalHeader()->setVisible(false);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);

    for (int row = 0; row < items.size(); ++row) {
        const core::ItemRecord& item = items.at(row);

        QStringList measurements;
        for (const core::Measurement& m : item.measurements) {
            measurements << QStringLiteral("%1=%2 %3")
                                .arg(m.key)
                                .arg(m.value, 0, 'f', 4)
                                .arg(m.unit);
        }

        table->setItem(row, 0, new QTableWidgetItem(item.itemId));
        auto* verdictItem = new QTableWidgetItem(item.verdict);
        verdictItem->setForeground(verdictColor(item.verdict));
        table->setItem(row, 1, verdictItem);
        table->setItem(row, 2, new QTableWidgetItem(QString::number(item.elapsedMs)));
        table->setItem(row, 3, new QTableWidgetItem(measurements.join(QStringLiteral("  "))));
        table->setItem(row, 4, new QTableWidgetItem(item.message));
    }

    if (items.isEmpty()) {
        layout->addWidget(new QLabel(QStringLiteral("这次运行没有明细记录。")));
    } else {
        layout->addWidget(table);
    }

    auto* closeButton = new QPushButton(QStringLiteral("关闭"), &dialog);
    connect(closeButton, &QPushButton::clicked, &dialog, &QDialog::accept);
    layout->addWidget(closeButton, 0, Qt::AlignRight);

    dialog.exec();
}

void MainWindow::flushUplink()
{
    if (!m_uplink) {
        QMessageBox::information(this, QStringLiteral("未配置 MES"),
                                 QStringLiteral("启动时未指定 MES 地址，无法上报。"));
        return;
    }
    m_uplink->flushNow();
}

void MainWindow::onPendingChanged(int pending)
{
    if (m_pendingLabel)
        m_pendingLabel->setText(QString::number(pending));
    statusBar()->showMessage(QStringLiteral("待上报 %1 条").arg(pending), 3000);
}

// ------------------------------------------------------------------ 状态

void MainWindow::setRunning(bool running)
{
    m_startBtn->setEnabled(!running);
    m_stopBtn->setEnabled(running);
    // 跑到一半换计划，出来的报告会张冠李戴
    m_planCombo->setEnabled(!running);
    m_operator->setEnabled(!running);
}

void MainWindow::setVerdictBanner(const QString& text, const QString& verdict)
{
    const QColor color = verdictColor(verdict);
    m_verdictBanner->setText(text);
    m_verdictBanner->setStyleSheet(
        QStringLiteral("QLabel{background:rgba(%1,%2,%3,20);color:rgb(%1,%2,%3);"
                       "border:2px solid rgb(%1,%2,%3);font-size:26px;font-weight:bold;"
                       "padding:8px 24px;border-radius:6px;}")
            .arg(color.red()).arg(color.green()).arg(color.blue()));
}
