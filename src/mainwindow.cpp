/*
 * Copyright (c) 2026 Wolif
 * All rights reserved.
 */
#include "mainwindow.h"
#include "Process/process_flow_factory.h"
#include "Process/process_unit_factory.h"
#include "Method/method_register.h"
#include "Method/meta.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QLineEdit>
#include <QSpinBox>
#include <QMessageBox>
#include <QPainter>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextEdit>
#include <QTime>
#include <QTimer>
#include <iostream>
#include <tuple>
#include <unistd.h>
#include <vector>
#include <QComboBox>
#include <QDebug>
#include <QDir>
#include <QDateTime>
#include <QFile>
#include <QTextStream>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QMessageBox>
#include <QInputDialog>
#include <QStringList>

#include <functional>
#include "Event/events.h"
#include "Event/event_bus.h"

#include "mvc/controller.h"
#include "mvc/models.h"
#include "trajectory_widget.h"
#include "profile_widget.h"
#include "Method/method_register.h"  // direct access, temporary
#include "production_record.h"

// Global: pointer to device method tree widget, set when created
static QTreeWidget* g_devTreeRef = nullptr;

// Global callback: refresh production table when new record arrives
std::function<void()> g_refreshProductionTable = nullptr;

// Global: auto add production record when process finishes
static void AutoAddProductionRecord(bool success, const std::string& process_name) {
    auto& mgr = wolif::production::ProductionRecordManager::instance();
    wolif::production::ProductionRecord rec;
    rec.input_time = wolif::production::ProductionRecordManager::NowString();
    rec.finish_time = rec.input_time;
    rec.part_no = "DEMO-PART-001";
    rec.process_name = process_name;
    rec.operator_name = "操作员";
    rec.success = success;
    rec.remark = success ? "工艺执行成功" : "工艺执行失败";
    rec.process_sequence = nlohmann::ordered_json::array({"精定位", "粗定位", "旋转", "打磨", "切割", "换刀", "刀检", "翻面", "完工"});
    rec.total_duration_sec = 30;
    mgr.AddRecord(rec);
    std::cout << "[Production] Auto record added: " << process_name << " success=" << success << std::endl;
}

namespace {
const char* kNavItems[] = {"运行控制", "相机测试", "设备监控", "工艺编排", "刀库管理",
                           "参数配置", "轨迹管理", "日志中心", "生产记录", "线扫测试",
                           "非夕测试"};
// 工程师专属页索引
const int kEngPages[] = {3, 5, 6, 7};
}

MainWindow::MainWindow(wolif::hmi::AppModel* app, wolif::hmi::RecipeModel* recipe,
                       wolif::hmi::ToolRackModel* rack, wolif::hmi::DeviceModel* dev,
                       wolif::hmi::TrajectoryModel* traj, wolif::hmi::LogModel* log,
                       wolif::hmi::CameraModel* cam, wolif::hmi::ProfileModel* profile,
                       wolif::hmi::Controller* ctrl, QWidget* parent)
    : QMainWindow(parent), app_(app), recipe_(recipe), rack_(rack),
      dev_(dev), traj_(traj), log_(log), cam_(cam), profile_(profile), ctrl_(ctrl) {
    // Initialize production record manager FIRST: subscribe to events before process starts
    std::cout << "[DEBUG] Initializing ProductionRecordManager..." << std::endl;
    wolif::production::ProductionRecordManager::instance();
    std::cout << "[DEBUG] ProductionRecordManager initialized!" << std::endl;
    setWindowTitle("追知工程 · CenterControl HMI (MVC)");
    setObjectName("MainWindow");

    auto* root = new QWidget;
    auto* rootL = new QVBoxLayout(root);
    rootL->setContentsMargins(18, 12, 18, 10);
    rootL->setSpacing(10);

    rootL->addWidget(buildTitleBar());
    rootL->addWidget(buildStatusBar());

    auto* main = new QHBoxLayout;
    main->setSpacing(12);
    main->addWidget(buildNav());
    stacked_ = new QStackedWidget;
    stacked_->addWidget(buildP1());  // 0
    stacked_->addWidget(buildCameraPage());  // 1: Camera test
    stacked_->addWidget(buildP2());  // 2
    stacked_->addWidget(buildP3());  // 2
    stacked_->addWidget(buildP4());  // 3
    stacked_->addWidget(buildP5());  // 4
    stacked_->addWidget(buildP6());  // 5
    stacked_->addWidget(buildP7());  // 6
    stacked_->addWidget(buildProduction());  // 7: Production records
    stacked_->addWidget(buildSrlTestPage());  // 8: 线扫测试（SR7Link）
    stacked_->addWidget(buildFlexivTestPage());  // 9: 非夕设备测试（Modbus）
    // 导航 → 页面切换（stacked_ 已创建，再 connect）
    connect(navList_, &QListWidget::currentRowChanged, stacked_,
            &QStackedWidget::setCurrentIndex);
    main->addWidget(stacked_, 1);
    rootL->addLayout(main, 1);

    auto* footer = new QHBoxLayout;
    lastEventLabel_ = new QLabel;
    lastEventLabel_->setProperty("class", "footer-event");
    footer->addWidget(lastEventLabel_);
    footer->addStretch();
    auto* ver = new QLabel("v0.5.0 · MVC · event_bus 广播驱动 · 离线仿真");
    ver->setProperty("class", "footer-ver");
    footer->addWidget(ver);
    rootL->addLayout(footer);

    setCentralWidget(root);

    // ---------- Model 信号 → View 重绘 ----------
    connect(app_, &wolif::hmi::AppModel::roleChanged, this, &MainWindow::onRoleChanged);
    connect(app_, &wolif::hmi::AppModel::runStateChanged, this, &MainWindow::onRunStateChanged);
    connect(app_, &wolif::hmi::AppModel::stepChanged, this, &MainWindow::onStepChanged);
    connect(app_, &wolif::hmi::AppModel::eventChanged, this, &MainWindow::onEventChanged);

    connect(recipe_, &wolif::hmi::RecipeModel::listChanged, this, &MainWindow::onRecipeListChanged);
    connect(recipe_, &wolif::hmi::RecipeModel::selChanged, this, &MainWindow::onRecipeSelChanged);

    connect(rack_, &wolif::hmi::ToolRackModel::selChanged, this, &MainWindow::onToolSelChanged);
    connect(rack_, &wolif::hmi::ToolRackModel::changed, this, &MainWindow::onToolChanged);

    connect(dev_, &wolif::hmi::DeviceModel::devChanged, this, &MainWindow::onDevChanged);
    connect(dev_, &wolif::hmi::DeviceModel::motorChanged, this, &MainWindow::onMotorChanged);

    connect(traj_, &wolif::hmi::TrajectoryModel::selChanged, this, &MainWindow::onTrajChanged);

    connect(log_, &wolif::hmi::LogModel::appended, this, &MainWindow::onLogAppended);
    connect(log_, &wolif::hmi::LogModel::filterChanged, this, &MainWindow::onLogFilterChanged);
    connect(ctrl_, &wolif::hmi::Controller::configSnapshotForwarded,
            this, &MainWindow::onConfigSnapshot);

    // 初始渲染
    onRoleChanged();
    onRunStateChanged();
    onStepChanged();
    onEventChanged();
    onRecipeListChanged();
    onRecipeSelChanged(recipe_->selStep);
    onToolSelChanged(rack_->sel);
    onToolChanged();
    onDevChanged(-1);
    onMotorChanged();
    onTrajChanged(traj_->sel);
    for (int i = 0; i < 6; ++i) onLogAppended(QString());
    onLogFilterChanged();

    // 线扫/非夕测试：订阅驱动回发的响应事件。订阅回调跑在 EventBus dispatcher
    // 线程，只 emit Qt 信号；槽在 GUI 线程回显（页面控件由 build 函数先创建）。
    sub_srl_resp_ = i_Event_Bus.subscribe<wolif::event::SrlResponseEvent>(
        wolif::event::SrlResponseEvent::kTopic,
        [this](const wolif::event::SrlResponseEvent& e) {
            emit srlResponseReceived(QString::fromStdString(e.action),
                                     e.ok, e.rc,
                                     QString::fromStdString(e.message));
        });
    sub_flexiv_resp_ = i_Event_Bus.subscribe<wolif::event::FlexivResponseEvent>(
        wolif::event::FlexivResponseEvent::kTopic,
        [this](const wolif::event::FlexivResponseEvent& e) {
            emit flexivResponseReceived(QString::fromStdString(e.action),
                                        e.ok, e.rc,
                                        QString::fromStdString(e.message));
        });
    connect(this, &MainWindow::srlResponseReceived,
            this, &MainWindow::onSrlResponse);
    connect(this, &MainWindow::flexivResponseReceived,
            this, &MainWindow::onFlexivResponse);
}

MainWindow::~MainWindow() = default;

/* ================= 框架（纯控件） ================= */

QWidget* MainWindow::buildTitleBar() {
    auto* bar = new QWidget;
    bar->setProperty("class", "titlebar");
    auto* l = new QHBoxLayout(bar);
    l->setContentsMargins(4, 0, 4, 0);
    auto* brand = new QLabel("● 追知工程 · CenterControl HMI");
    brand->setProperty("class", "brand");
    l->addWidget(brand);
    l->addStretch();
    auto* minBtn = new QPushButton("—");
    auto* maxBtn = new QPushButton("□");
    auto* closeBtn = new QPushButton("✕");
    closeBtn->setProperty("class", "win-close");
    for (auto* b : {minBtn, maxBtn, closeBtn}) {
        b->setProperty("class", "win-btn");
        b->setFixedSize(30, 26);
        l->addWidget(b);
    }
    connect(minBtn, &QPushButton::clicked, this, &QWidget::showMinimized);
    connect(maxBtn, &QPushButton::clicked, this, [this] {
        isMaximized() ? showNormal() : showMaximized();
    });
    connect(closeBtn, &QPushButton::clicked, this, &QWidget::close);
    return bar;
}

QWidget* MainWindow::buildStatusBar() {
    auto* bar = new QWidget;
    bar->setProperty("class", "statusbar");
    auto* l = new QHBoxLayout(bar);
    l->setContentsMargins(16, 0, 16, 0);
    l->setSpacing(12);

    runBadge_ = new QLabel;
    runBadge_->setProperty("class", "badge idle");
    l->addWidget(runBadge_);

    gRecipe_ = new QLabel;
    gStep_ = new QLabel;
    gFlexiv_ = new QLabel("非夕：在线");
    gFlexiv_->setStyleSheet("color:#22A06B;font-weight:600;");
    for (auto* lbl : {gRecipe_, gStep_, gFlexiv_}) {
        lbl->setProperty("class", "stat-item");
        l->addWidget(lbl);
    }
    l->addStretch();

    gRole_ = new QLabel;
    gRole_->setProperty("class", "stat-item");
    l->addWidget(gRole_);

    roleOpBtn_ = new QPushButton("操作员");
    roleEngBtn_ = new QPushButton("工程师");
    roleOpBtn_->setProperty("class", "role-btn");
    roleEngBtn_->setProperty("class", "role-btn on");
    roleOpBtn_->setCheckable(true);
    roleEngBtn_->setCheckable(true);
    connect(roleOpBtn_, &QPushButton::clicked, this, [this] {
        ctrl_->handleCmd("role", "操作员");
    });
    connect(roleEngBtn_, &QPushButton::clicked, this, [this] {
        ctrl_->handleCmd("role", "工程师");
    });
    l->addWidget(roleOpBtn_);
    l->addWidget(roleEngBtn_);
    return bar;
}

QWidget* MainWindow::buildNav() {
    auto* nav = new QWidget;
    nav->setProperty("class", "nav");
    nav->setFixedWidth(190);
    auto* l = new QVBoxLayout(nav);
    l->setContentsMargins(10, 10, 10, 10);
    l->setSpacing(4);
    auto* title = new QLabel("导 航");
    title->setProperty("class", "nav-title");
    l->addWidget(title);

    navList_ = new QListWidget;
    navList_->setProperty("class", "nav-list");
    for (const auto* it : kNavItems) {
        auto* item = new QListWidgetItem(QString::fromUtf8(it));
        item->setSizeHint(QSize(0, 42));
        navList_->addItem(item);
    }
    // 注意：stacked_ 由构造顺序保证在此之后创建，connect 移到构造函数
    l->addWidget(navList_, 1);
    return nav;
}

/* ================= P1 运行控制 ================= */

QWidget* MainWindow::buildP1() {
    auto* page = new QWidget;
    auto* l = new QVBoxLayout(page);
    l->setContentsMargins(16, 16, 16, 16);
    l->setSpacing(14);

    auto* top = new QHBoxLayout;
    top->setSpacing(12);

    auto* leftCard = new QFrame;
    leftCard->setProperty("class", "card");
    auto* ll = new QVBoxLayout(leftCard);
    auto* t1 = new QLabel("执行选择");
    t1->setProperty("class", "card-title");
    ll->addWidget(t1);
    auto* selRow = new QHBoxLayout;
    auto* recipeSel = new QComboBox;
    recipeSel->addItems({
        "完整工艺流程（9 步）",
        "打磨-单步",
        "切割-单步",
        "精定位-单步",
        "换刀-单步",
        "翻面-单步",
        "完工-单步"
    });
    auto* paramIn = new QLineEdit; paramIn->setPlaceholderText("参数值");
    paramIn->setProperty("class", "input");
    auto* singleChk = new QCheckBox("单步执行");
    selRow->addWidget(recipeSel, 1);
    connect(recipeSel, QOverload<int>::of(&QComboBox::activated),
            this, [this, recipeSel](int index) {
                QString text = recipeSel->itemText(index);
                rebuildFlowChart(text);
                if (ctrl_) ctrl_->setCurrentFlow(text);
            });
    selRow->addWidget(paramIn);
    selRow->addWidget(singleChk);
    ll->addLayout(selRow);

    auto* t2 = new QLabel("工艺进度");
    t2->setProperty("class", "card-title");
    ll->addWidget(t2);

    // Process flow chart: 7 unit boxes
    flowWidget_ = new QWidget;
    flowLayout_ = new QHBoxLayout(flowWidget_);
    flowLayout_->setSpacing(8);
    ll->addWidget(flowWidget_);
    // Initial build: full process
    rebuildFlowChart(QString("完整工艺流程（9 步）"));
    progress_ = new QProgressBar;
    progress_->setRange(0, app_->totalSteps);
    progress_->setValue(0);
    progress_->setProperty("class", "progress");
    ll->addWidget(progress_);

    auto* infoRow = new QHBoxLayout;
    curUnit_ = new QLabel;
    curStepIdx_ = new QLabel;
    curState_ = new QLabel;
    for (auto* lbl : {curUnit_, curStepIdx_, curState_}) {
        lbl->setProperty("class", "stat-item");
        infoRow->addWidget(lbl);
    }
    ll->addLayout(infoRow);
    top->addWidget(leftCard, 1);

    auto* rightCard = new QFrame;
    rightCard->setProperty("class", "card");
    rightCard->setFixedWidth(360);
    // === Device Method Tree (left sidebar) ===
    auto* devTreeCard = new QFrame;
    devTreeCard->setFrameShape(QFrame::StyledPanel);
    auto* devTreeL = new QVBoxLayout(devTreeCard);
    devTreeL->setContentsMargins(8,8,8,8);

    auto* devTitle = new QLabel("设备方法");
    devTitle->setStyleSheet("font-weight: bold; font-size: 14px;");
    devTreeL->addWidget(devTitle);

    // Device method tree panel
    auto* devPanel = new QWidget;
    auto* devLayout = new QVBoxLayout(devPanel);
    devLayout->setContentsMargins(8, 8, 8, 8);
    devLayout->setSpacing(6);

    // Title
    auto* devTreeTitle = new QLabel("设备方法树");
    devTitle->setStyleSheet("font-weight:600; font-size:14px; color:#1A1B1C; padding:4px 0;");
    devLayout->addWidget(devTreeTitle);

    // Tree widget
    auto* devTree = new QTreeWidget;
    devTree->setHeaderHidden(true);
    devTree->setMaximumWidth(280);
    devTree->setMinimumWidth(220);
    devTree->setStyleSheet(R"(
        QTreeWidget {
            border: 1px solid #E4E3DD;
            border-radius: 8px;
            background: white;
            padding: 6px;
            font-size: 13px;
        }
        QTreeWidget::item {
            padding: 4px 2px;
        }
        QTreeWidget::item:has-children {
            font-weight: 600;
            color: #2B6CB0;
        }
        QTreeWidget::item:selected {
            background: #EBF8FF;
            color: #2B6CB0;
            border-radius: 4px;
        }
    )");
    g_devTreeRef = devTree;

    // Pull all methods from MethodRegistry
    auto& reg = wolif::meta::MethodRegistry::instance();
    auto allMethods = reg.all_methods();
    std::cout << "[UI] Building device tree with " << allMethods.size() << " methods" << std::endl;

    QMap<QString, QTreeWidgetItem*> deviceItems;
    int methodCount = 0;
    for (const auto& meta : allMethods) {
        size_t dot1 = meta.find('.');
        if (dot1 == std::string::npos) continue;

        QString dev = QString::fromStdString(meta.substr(0, dot1));
        QString method = QString::fromStdString(meta.substr(dot1 + 1));

        QTreeWidgetItem* devItem = deviceItems.value(dev, nullptr);
        if (!devItem) {
            devItem = new QTreeWidgetItem(devTree, {dev.toUpper()});
            devItem->setIcon(0, style()->standardIcon(QStyle::SP_DriveHDIcon));
            deviceItems[dev] = devItem;
            devTree->expandItem(devItem);
        }
        auto* methodItem = new QTreeWidgetItem(devItem, {method});
        methodItem->setForeground(0, QColor("#4A5568"));
        methodCount++;
    }
    devLayout->addWidget(devTree);

    // Bottom hint
    auto* devTreeHint = new QLabel(QString("共 %1 个方法").arg(methodCount));
    devTreeHint->setStyleSheet("font-size:11px; color:#718096; padding:2px 4px;");
    devTreeHint->setAlignment(Qt::AlignCenter);
    devLayout->addWidget(devTreeHint);

    // Double click to run method（flexiv.* 真执行；其他方法保持占位提示）
    QObject::connect(devTree, &QTreeWidget::itemDoubleClicked, [](QTreeWidgetItem* item, int column) {
        if (!item || item->childCount() != 0) return;  // it's a method, not a device
        const QString name = item->text(column);
        const QString full = item->parent()
                                 ? (item->parent()->text(0).toLower() + "." + name)
                                 : name;
        using Reg = wolif::meta::MethodRegistry;
        if (full == wolif::meta::kFlexivOpen) {
            bool ok = false;
            const QString v = QInputDialog::getText(
                nullptr, "打开非夕连接", "ip,port（默认 192.168.2.100,502）:",
                QLineEdit::Normal, "192.168.2.100,502", &ok);
            if (!ok) return;
            auto fn = Reg::instance().look_up<int(std::string, int)>(wolif::meta::kFlexivOpen);
            if (!fn) { QMessageBox::information(nullptr, "执行", "flexiv.open.connection 未注册（设备离线？）"); return; }
            const QStringList sp = v.split(',');
            const int rc = fn(sp.value(0).toStdString(), sp.value(1).toInt());
            QMessageBox::information(nullptr, "执行",
                rc == 0 ? "✅ 连接成功" : QString("❌ 连接失败 rc=%1").arg(rc));
            return;
        }
        if (full == wolif::meta::kFlexivClose) {
            auto fn = Reg::instance().look_up<void()>(wolif::meta::kFlexivClose);
            if (!fn) { QMessageBox::information(nullptr, "执行", "flexiv.close.connection 未注册"); return; }
            fn();
            QMessageBox::information(nullptr, "执行", "✅ 已关闭 Modbus 连接");
            return;
        }
        if (full == wolif::meta::kFlexivMove) {
            bool ok = false;
            const QString v = QInputDialog::getText(
                nullptr, "走点位", "P1x,P1y,P1z,P2x,P2y,P2z (mm, 逗号分隔):",
                QLineEdit::Normal, "0,0,0,10,0,0", &ok);
            if (!ok) return;
            const QStringList sp = v.split(',');
            if (sp.size() != 6) { QMessageBox::information(nullptr, "执行", "需要 6 个数值（P1x,P1y,P1z,P2x,P2y,P2z）"); return; }
            std::vector<double> p1, p2;
            for (int i = 0; i < 3; ++i) p1.push_back(sp[i].toDouble());
            for (int i = 3; i < 6; ++i) p2.push_back(sp[i].toDouble());
            auto fn = Reg::instance().look_up<int(const std::vector<double>&,
                                                  const std::vector<double>&)>(
                wolif::meta::kFlexivMove);
            if (!fn) { QMessageBox::information(nullptr, "执行", "flexiv.move.robot 未注册"); return; }
            const int rc = fn(p1, p2);
            QMessageBox::information(nullptr, "执行",
                rc == 0 ? "✅ 已下发目标点位（寄存器 144）"
                        : QString("❌ 下发失败 rc=%1（-1=未连接 -2=参数错 -3=写寄存器失败）").arg(rc));
            return;
        }
        if (full == wolif::meta::kFlexivReadPos) {
            auto fn = Reg::instance().look_up<std::vector<double>()>(wolif::meta::kFlexivReadPos);
            if (!fn) { QMessageBox::information(nullptr, "执行", "flexiv.read.position 未注册"); return; }
            const auto pos = fn();
            if (pos.size() < 3) { QMessageBox::information(nullptr, "执行", "❌ 读点位失败（未连接或读取失败）"); return; }
            QMessageBox::information(nullptr, "执行",
                QString("✅ 当前末端位置 x=%1  y=%2  z=%3 (mm)")
                    .arg(pos[0], 0, 'f', 3).arg(pos[1], 0, 'f', 3).arg(pos[2], 0, 'f', 3));
            return;
        }
        // 其他方法：原占位提示
        bool ok;
        QString val = QInputDialog::getText(nullptr, "执行方法",
            name + " (输入参数值):", QLineEdit::Normal, "0", &ok);
        if (ok) {
            QMessageBox::information(nullptr, "执行",
                "调用: " + name + "(" + val + ")\n(stub 模式下模拟成功)");
        }
    });

    devTreeL->addWidget(devTree);

    auto* rl = new QVBoxLayout(rightCard);
    auto* t3 = new QLabel("命令区 CommandPad");
    t3->setProperty("class", "card-title");
    rl->addWidget(t3);
    auto* cmdGrid = new QGridLayout;
    btnStart_ = new QPushButton("开始");
    btnPause_ = new QPushButton("暂停");
    btnResume_ = new QPushButton("继续");
    btnStop_ = new QPushButton("停止");
    btnStart_->setProperty("class", "btn ok");
    btnPause_->setProperty("class", "btn warn");
    btnStop_->setProperty("class", "btn danger");
    cmdGrid->addWidget(btnStart_, 0, 0);
    cmdGrid->addWidget(btnPause_, 0, 1);
    cmdGrid->addWidget(btnResume_, 1, 0);
    cmdGrid->addWidget(btnStop_, 1, 1);
    for (auto* b : {btnStart_, btnPause_, btnResume_, btnStop_}) {
        b->setMinimumHeight(46);
    }
    // 交互 → Controller（转译为 ui.cmd 广播）
    connect(btnStart_, &QPushButton::clicked, this,
            [this] { ctrl_->handleCmd("start"); });
    connect(btnPause_, &QPushButton::clicked, this,
            [this] { ctrl_->handleCmd("pause"); });
    connect(btnResume_, &QPushButton::clicked, this,
            [this] { ctrl_->handleCmd("resume"); });
    connect(btnStop_, &QPushButton::clicked, this,
            [this] { ctrl_->handleCmd("stop"); });
    rl->addLayout(cmdGrid);
    auto* hint = new QLabel("按钮可用性由状态机计算（Model 驱动 View）：\n"
                            "待机→开始可点；运行→暂停/停止；暂停→继续/停止。");
    hint->setProperty("class", "hint");
    hint->setWordWrap(true);
    rl->addWidget(hint);
    top->addWidget(devTreeCard);  // device method tree
    top->addWidget(rightCard);
    l->addLayout(top);

    auto* t4 = new QLabel("实时状态卡");
    t4->setProperty("class", "card-title");
    l->addWidget(t4);

    // Event monitor panel
    eventMonitor_ = new QTextEdit;
    eventMonitor_->setReadOnly(true);
    eventMonitor_->setMaximumHeight(250);
    eventMonitor_->setPlaceholderText("事件监控...");
    l->addWidget(eventMonitor_);

    auto* cards = new QHBoxLayout;
    cards->setSpacing(10);
    auto mkScard = [](const QString& k, QLabel*& v) {
        auto* frame = new QFrame;
        frame->setProperty("class", "scard");
        auto* vl = new QVBoxLayout(frame);
        vl->setSpacing(2);
        auto* kl = new QLabel(k);
        kl->setProperty("class", "scard-k");
        v = new QLabel("—");
        v->setProperty("class", "scard-v");
        v->setAlignment(Qt::AlignCenter);
        vl->addWidget(kl);
        vl->addWidget(v);
        return frame;
    };
    cards->addWidget(mkScard("执行状态", scState_));
    cards->addWidget(mkScard("当前单元", scUnit_));
    cards->addWidget(mkScard("工艺步", scStep_));
    l->addLayout(cards);
    return page;
}

/* ================= P2 设备监控 ================= */


QWidget* MainWindow::buildCameraPage() {
    auto* page = new QWidget;
    auto* l = new QVBoxLayout(page);
    l->setContentsMargins(24, 24, 24, 24);
    l->setSpacing(16);

    auto* title = new QLabel("相机测试（实时预览）");
    title->setProperty("class", "card-title");
    title->setStyleSheet("font-size: 18px; font-weight: 60px;");
    l->addWidget(title);

    auto* camCard = new QFrame;
    camCard->setProperty("class", "card");
    auto* camL = new QVBoxLayout(camCard);
    camL->setSpacing(12);
    camL->setContentsMargins(16, 16, 16, 16);

    // 实时预览
    camPreview_ = new QLabel;
    camPreview_->setMinimumSize(640, 480);
    camPreview_->setAlignment(Qt::AlignCenter);
    camPreview_->setStyleSheet(
        "background:#111111; color:#667; border:1px solid #333;"
        " border-radius:6px; font-size:14px;");
    camPreview_->setText("等待相机数据…");
    camL->addWidget(camPreview_, 1);

    camInfo_ = new QLabel("—");
    camInfo_->setProperty("class", "stat-item");
    camL->addWidget(camInfo_);

    if (cam_) {
        connect(cam_, &wolif::hmi::CameraModel::frameChanged,
                this, &MainWindow::onCameraFrameChanged);
    }

    auto* btnCapture = new QPushButton("📷 拍照");
    btnCapture->setFixedHeight(36);
    auto* camResult = new QLabel("未拍照");
    camResult->setProperty("class", "stat-item");
    camResult->setWordWrap(true);
    camL->addWidget(btnCapture);
    camL->addWidget(camResult);

    l->addWidget(camCard, 1);

    connect(btnCapture, &QPushButton::clicked, this, [this, camResult] {
        auto fn = wolif::meta::MethodRegistry::instance()
                      .look_up<std::string()>("vision.capture");
        if (!fn) {
            camResult->setText("❌ vision.capture 未注册");
            return;
        }
        std::string path = fn();
        if (path.empty()) {
            camResult->setText("❌ 拍照失败（见日志）");
        } else {
            camResult->setText(QString("✅ 已保存:\n") + QString::fromStdString(path));
        }
    });

    return page;
}

/* ================= 线扫测试（SR7Link 在线线扫） ================= */

QWidget* MainWindow::buildSrlTestPage() {
    auto* page = new QWidget;
    auto* l = new QVBoxLayout(page);
    l->setContentsMargins(24, 24, 24, 24);
    l->setSpacing(16);

    auto* title = new QLabel("线扫测试（SR7Link 在线线扫）");
    title->setProperty("class", "card-title");
    title->setStyleSheet("font-size: 18px; font-weight: 60px;");
    l->addWidget(title);

    auto* card = new QFrame;
    card->setProperty("class", "card");
    auto* cl = new QVBoxLayout(card);
    cl->setSpacing(12);
    cl->setContentsMargins(16, 16, 16, 16);

    // 参数：控制器 IP / MapCoeff / MapCoeffInit（默认深视 192.168.0.10）
    auto* form = new QFormLayout;
    auto* ipEdit = new QLineEdit("192.168.0.10");
    auto* mcEdit = new QLineEdit("1.0");
    auto* miEdit = new QLineEdit("0.0");
    form->addRow("控制器 IP", ipEdit);
    form->addRow("MapCoeff", mcEdit);
    form->addRow("MapCoeffInit", miEdit);
    auto* progEdit = new QSpinBox;
    progEdit->setRange(0, 63);
    progEdit->setValue(0);
    form->addRow("配方号", progEdit);
    cl->addLayout(form);

    // 操作按钮
    auto* btns = new QHBoxLayout;
    btns->setSpacing(8);
    auto* bOpen    = new QPushButton("连接");
    auto* bStart   = new QPushButton("开始扫描");
    auto* bMeasure = new QPushButton("测量");
    auto* bSingle  = new QPushButton("单条测量");
    auto* bSwitchProgram = new QPushButton("切换配方");
    auto* bProbeProgram  = new QPushButton("探测配方");
    auto* bStatus  = new QPushButton("状态");
    auto* bStop    = new QPushButton("停止");
    auto* bClose   = new QPushButton("断开");
    for (auto* b : {bOpen, bStart, bMeasure, bSingle, bSwitchProgram, bProbeProgram, bStatus, bStop, bClose})
        b->setFixedHeight(34);
    btns->addWidget(bOpen);
    btns->addWidget(bStart);
    btns->addWidget(bMeasure);
    btns->addWidget(bSingle);
    btns->addWidget(bSwitchProgram);
    btns->addWidget(bProbeProgram);
    btns->addWidget(bStatus);
    btns->addWidget(bStop);
    btns->addWidget(bClose);
    cl->addLayout(btns);

    // 结果回显（srlink.resp 响应在 GUI 线程写入，见 onSrlResponse）
    srlResult_ = new QTextEdit;
    srlResult_->setReadOnly(true);
    srlResult_->setMaximumHeight(280);
    srlResult_->setPlaceholderText("操作结果…");
    cl->addWidget(srlResult_, 1);
    l->addWidget(card, 1);

    // 前后端松耦合：按钮只把请求发布到事件总线（srlink.req），驱动订阅执行
    // 后回发 srlink.resp → onSrlResponse() 回显。UI 不再直接查询 MethodRegistry。
    connect(bOpen, &QPushButton::clicked, this, [ipEdit] {
        wolif::event::SrlRequestEvent req;
        req.action = "open";
        req.ip = ipEdit->text().toStdString();
        req.device_id = 0;
        req.timeout_ms = 2000;
        wolif::event::EventBus::instance().publish(wolif::event::topic::kSrlReq, req);
    });
    connect(bStart, &QPushButton::clicked, this, [] {
        wolif::event::SrlRequestEvent req;
        req.action = "start";
        req.device_id = 0;
        wolif::event::EventBus::instance().publish(wolif::event::topic::kSrlReq, req);
    });
    connect(bMeasure, &QPushButton::clicked, this, [ipEdit, mcEdit, miEdit] {
        wolif::event::SrlRequestEvent req;
        req.action = "measure";
        req.ip = ipEdit->text().toStdString();
        req.map_coeff = mcEdit->text().toDouble();
        req.map_coeff_init = miEdit->text().toDouble();
        wolif::event::EventBus::instance().publish(wolif::event::topic::kSrlReq, req);
    });
    connect(bSingle, &QPushButton::clicked, this, [ipEdit, mcEdit, miEdit] {
        wolif::event::SrlRequestEvent req;
        req.action = "single";
        req.ip = ipEdit->text().toStdString();
        req.map_coeff = mcEdit->text().toDouble();
        req.map_coeff_init = miEdit->text().toDouble();
        wolif::event::EventBus::instance().publish(wolif::event::topic::kSrlReq, req);
    });
    connect(bSwitchProgram, &QPushButton::clicked, this, [ipEdit, progEdit] {
        wolif::event::SrlRequestEvent req;
        req.action = "switch_program";
        req.ip = ipEdit->text().toStdString();
        req.program = progEdit->value();
        wolif::event::EventBus::instance().publish(wolif::event::topic::kSrlReq, req);
    });
    connect(bProbeProgram, &QPushButton::clicked, this, [ipEdit] {
        wolif::event::SrlRequestEvent req;
        req.action = "probe_program";
        req.ip = ipEdit->text().toStdString();
        wolif::event::EventBus::instance().publish(wolif::event::topic::kSrlReq, req);
    });
    connect(bStatus, &QPushButton::clicked, this, [] {
        wolif::event::SrlRequestEvent req;
        req.action = "status";
        req.device_id = 0;
        wolif::event::EventBus::instance().publish(wolif::event::topic::kSrlReq, req);
    });
    connect(bStop, &QPushButton::clicked, this, [] {
        wolif::event::SrlRequestEvent req;
        req.action = "stop";
        req.device_id = 0;
        wolif::event::EventBus::instance().publish(wolif::event::topic::kSrlReq, req);
    });
    connect(bClose, &QPushButton::clicked, this, [] {
        wolif::event::SrlRequestEvent req;
        req.action = "close";
        req.device_id = 0;
        wolif::event::EventBus::instance().publish(wolif::event::topic::kSrlReq, req);
    });

    // 采集轮廓波形（仿官方 EdgeImaging：黑底 + 黄色轮廓 + X/Z 刻度）
    auto* profTitle = new QLabel("采集轮廓（传感头 A）");
    profTitle->setProperty("class", "card-title");
    cl->addWidget(profTitle);
    srlProfileView_ = new wolif::hmi::ProfileWidget;
    srlProfileView_->setMinimumHeight(300);
    cl->addWidget(srlProfileView_, 1);
    srlProfileInfo_ = new QLabel("等待单条测量提交（CSV 落盘后自动刷新）");
    srlProfileInfo_->setProperty("class", "stat-item");
    cl->addWidget(srlProfileInfo_);

    if (profile_) {
        connect(profile_, &wolif::hmi::ProfileModel::profileChanged,
                this, &MainWindow::onProfileChanged);
    }

    return page;
}

/* ================= 非夕设备测试（Modbus：连接状态监控 · 走点位 · 读点位） ================= */

QWidget* MainWindow::buildFlexivTestPage() {
    auto* page = new QWidget;
    auto* l = new QVBoxLayout(page);
    l->setContentsMargins(24, 24, 24, 24);
    l->setSpacing(16);

    auto* title = new QLabel("非夕设备测试（Modbus TCP）");
    title->setProperty("class", "card-title");
    title->setStyleSheet("font-size: 18px; font-weight: 60px;");
    l->addWidget(title);

    auto* card = new QFrame;
    card->setProperty("class", "card");
    auto* cl = new QVBoxLayout(card);
    cl->setSpacing(12);
    cl->setContentsMargins(16, 16, 16, 16);

    // 连接参数（WSL 内程序连不到机器人直连网段，走 Windows 端口转发：
    // 192.168.2.88:1502 → 机器人 192.168.2.100:502。此配置为现场可用链路。）
    auto* form = new QFormLayout;
    auto* ipEdit = new QLineEdit("192.168.2.88");
    auto* portEdit = new QLineEdit("1502");
    form->addRow("机器人 IP", ipEdit);
    form->addRow("Modbus 端口", portEdit);
    cl->addLayout(form);

    // 连接状态监控栏（去掉"打开连接"按钮：页面加载自动连接 + QTimer 轮询 check）
    auto* connRow = new QHBoxLayout;
    auto* connLbl = new QLabel("连接状态：");
    flexivConnState_ = new QLabel("● 检测中…");
    flexivConnState_->setProperty("connected", false);
    flexivConnState_->setStyleSheet("color:#999;font-weight:600;");
    connRow->addWidget(connLbl);
    connRow->addWidget(flexivConnState_);
    connRow->addStretch();
    cl->addLayout(connRow);

    // 走点位参数：P1(x,y,z) P2(x,y,z)，单位 mm（写寄存器 144 起 12 个）
    auto* pform = new QFormLayout;
    auto mk3 = [](QLineEdit*& a, QLineEdit*& b, QLineEdit*& c) {
        auto* row = new QWidget;
        auto* hl = new QHBoxLayout(row);
        hl->setContentsMargins(0, 0, 0, 0);
        a = new QLineEdit("0"); b = new QLineEdit("0"); c = new QLineEdit("0");
        for (auto* e : {a, b, c}) e->setFixedWidth(90);
        hl->addWidget(a); hl->addWidget(new QLabel(",")); hl->addWidget(b);
        hl->addWidget(new QLabel(",")); hl->addWidget(c);
        hl->addStretch();
        return row;
    };
    QLineEdit *p1x = nullptr, *p1y = nullptr, *p1z = nullptr;
    QLineEdit *p2x = nullptr, *p2y = nullptr, *p2z = nullptr;
    pform->addRow("目标点 P1 (mm)", mk3(p1x, p1y, p1z));
    pform->addRow("目标点 P2 (mm)", mk3(p2x, p2y, p2z));
    cl->addLayout(pform);

    // 操作按钮（无"打开连接"：自动连接 + 状态监控；操作前未连接自动重连）
    auto* btns = new QHBoxLayout;
    btns->setSpacing(8);
    auto* bClose = new QPushButton("关闭连接");
    auto* bMove  = new QPushButton("走点位（下发 144）");
    auto* bRead  = new QPushButton("读点位（84~89）");
    for (auto* b : {bClose, bMove, bRead}) b->setFixedHeight(34);
    btns->addWidget(bClose);
    btns->addWidget(bMove);
    btns->addWidget(bRead);
    cl->addLayout(btns);

    // 结果回显（flexiv.resp 响应在 GUI 线程写入，见 onFlexivResponse）
    flexivResult_ = new QTextEdit;
    flexivResult_->setReadOnly(true);
    flexivResult_->setMaximumHeight(280);
    flexivResult_->setPlaceholderText("操作结果…");
    cl->addWidget(flexivResult_, 1);
    l->addWidget(card, 1);

    // 连接保障：已连接返回 true；否则用当前 IP/端口自动 open（与设备方法树一致的同步调用）
    auto ensureFlexiv = [ipEdit, portEdit](QString& err) -> bool {
        using Reg = wolif::meta::MethodRegistry;
        auto checkFn = Reg::instance().look_up<int()>(wolif::meta::kFlexivCheck);
        if (checkFn && checkFn() == 0) return true;
        auto openFn = Reg::instance().look_up<int(std::string, int)>(wolif::meta::kFlexivOpen);
        if (!openFn) { err = "flexiv.open.connection 未注册（设备离线？）"; return false; }
        const int rc = openFn(ipEdit->text().toStdString(), portEdit->text().toInt());
        if (rc != 0) { err = "自动连接失败 rc=" + QString::number(rc); return false; }
        return true;
    };

    // 连接状态监控：每 2s 只发 check 探测并显示状态，不自动连接、不自动重连。
    // （启动不自动连接：避免启动即触发 modbus_connect 断点暂停导致界面不显示；
    //   连接由走点位/读点位前的 ensureFlexiv 按需建立；OpenModbus 每次 open 都会先断开旧连接，
    //   循环自动 open 会把刚建立的连接打断，故轮询只检测状态，不做任何自动 open。）
    auto* connTimer = new QTimer(page);
    connTimer->setInterval(2000);
    QObject::connect(connTimer, &QTimer::timeout, this, [] {
        wolif::event::FlexivRequestEvent req;
        req.action = "check";
        wolif::event::EventBus::instance().publish(wolif::event::topic::kFlexivReq, req);
    });
    connTimer->start();

    connect(bClose, &QPushButton::clicked, this, [] {
        wolif::event::FlexivRequestEvent req;
        req.action = "close";
        wolif::event::EventBus::instance().publish(wolif::event::topic::kFlexivReq, req);
    });
    connect(bMove, &QPushButton::clicked, this,
            [this, ensureFlexiv, p1x, p1y, p1z, p2x, p2y, p2z] {
        QString err;
        if (!ensureFlexiv(err)) {
            if (flexivResult_) flexivResult_->append(QTime::currentTime().toString("HH:mm:ss") + "  ❌ " + err);
            return;
        }
        using Reg = wolif::meta::MethodRegistry;
        auto fn = Reg::instance().look_up<int(const std::vector<double>&,
                                              const std::vector<double>&)>(
            wolif::meta::kFlexivMove);
        if (!fn) {
            if (flexivResult_) flexivResult_->append(QTime::currentTime().toString("HH:mm:ss") + "  ❌ flexiv.move.robot 未注册");
            return;
        }
        std::vector<double> p1 = {p1x->text().toDouble(), p1y->text().toDouble(), p1z->text().toDouble()};
        std::vector<double> p2 = {p2x->text().toDouble(), p2y->text().toDouble(), p2z->text().toDouble()};
        const int rc = fn(p1, p2);
        if (flexivResult_) flexivResult_->append(QTime::currentTime().toString("HH:mm:ss") + "  " +
            (rc == 0 ? "✅ 已下发目标点位（寄存器 144）" :
                       "❌ 下发失败 rc=" + QString::number(rc) + "（-1=未连接 -2=参数错 -3=写寄存器失败）"));
    });
    connect(bRead, &QPushButton::clicked, this, [this, ensureFlexiv] {
        QString err;
        if (!ensureFlexiv(err)) {
            if (flexivResult_) flexivResult_->append(QTime::currentTime().toString("HH:mm:ss") + "  ❌ " + err);
            return;
        }
        using Reg = wolif::meta::MethodRegistry;
        auto fn = Reg::instance().look_up<std::vector<double>()>(wolif::meta::kFlexivReadPos);
        if (!fn) {
            if (flexivResult_) flexivResult_->append(QTime::currentTime().toString("HH:mm:ss") + "  ❌ flexiv.read.position 未注册");
            return;
        }
        auto pos = fn();
        if (pos.size() < 3) {
            if (flexivResult_) flexivResult_->append(QTime::currentTime().toString("HH:mm:ss") + "  ❌ 读点位失败（未连接或读取失败）");
            return;
        }
        // 按时间戳存 xyz 到 csv：flexiv_pos_<点击时刻>.csv，第一列 x 第二列 y 第三列 z
        const QString ts = QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss");
        const QString csvPath = QString("flexiv_pos_%1.csv").arg(ts);
        QFile f(csvPath);
        const bool existed = f.exists();
        if (f.open(QIODevice::Append | QIODevice::Text)) {
            QTextStream out(&f);
            if (!existed) out << "x,y,z\n";   // 表头：第一列 x 第二列 y 第三列 z
            out << QString::number(pos[0], 'f', 3) << ","
                << QString::number(pos[1], 'f', 3) << ","
                << QString::number(pos[2], 'f', 3) << "\n";
            f.close();
        }
        if (flexivResult_) flexivResult_->append(QTime::currentTime().toString("HH:mm:ss") + "  ✅ 当前末端位置 x=" +
            QString::number(pos[0], 'f', 3) + " mm  y=" + QString::number(pos[1], 'f', 3) +
            " mm  z=" + QString::number(pos[2], 'f', 3) + " mm  已存 " + csvPath);
    });

    return page;
}

/* ================= 线扫/非夕测试：事件总线响应回显（GUI 线程） ================= */

void MainWindow::onSrlResponse(const QString& action, bool ok, int rc,
                               const QString& message) {
    Q_UNUSED(action);
    if (!srlResult_) return;
    srlResult_->append(QTime::currentTime().toString("HH:mm:ss") + "  " +
                       (ok ? QString("✅ ") : QString("❌ rc=%1 ").arg(rc)) + message);
}

void MainWindow::onFlexivResponse(const QString& action, bool ok, int rc,
                                  const QString& message) {
    // 连接状态监控：check / open / close 同步更新状态栏
    if (action == "check" || action == "open" || action == "close") {
        if (flexivConnState_) {
            const bool connected = (action != "close") && ok;
            flexivConnState_->setProperty("connected", connected);
            flexivConnState_->setText(connected ? "● 已连接" : "● 未连接");
            flexivConnState_->setStyleSheet(connected ? "color:#22A06B;font-weight:600;"
                                                      : "color:#D64541;font-weight:600;");
        }
        if (action == "check") return;   // 轮询结果只更新状态栏，不刷操作日志
    }
    if (!flexivResult_) return;
    flexivResult_->append(QTime::currentTime().toString("HH:mm:ss") + "  " +
                          (ok ? QString("✅ ") : QString("❌ rc=%1 ").arg(rc)) + message);
}

QWidget* MainWindow::buildP2() {
    auto* page = new QWidget;
    auto* l = new QVBoxLayout(page);
    l->setContentsMargins(16, 16, 16, 16);
    l->setSpacing(14);

    auto* top = new QHBoxLayout;
    top->setSpacing(12);

    auto* devCard = new QFrame;
    devCard->setProperty("class", "card");
    auto* dl = new QVBoxLayout(devCard);
    auto* t1 = new QLabel("设备连接状态");
    t1->setProperty("class", "card-title");
    dl->addWidget(t1);
    auto* grid = new QGridLayout;
    grid->setSpacing(10);
    for (int i = 0; i < 4; ++i) {
        auto* f = new QFrame;
        f->setProperty("class", "dev-card");
        auto* fl = new QVBoxLayout(f);
        auto* row = new QHBoxLayout;
        auto* nm = new QLabel;
        nm->setProperty("class", "dev-name");
        nm->setText(dev_->dev[i].name);
        auto* st = new QLabel;
        st->setProperty("class", "dev-state");
        devState_[i] = st;
        row->addWidget(nm);
        row->addStretch();
        row->addWidget(st);
        fl->addLayout(row);
        auto* ipL = new QLabel(dev_->dev[i].ip);
        ipL->setProperty("class", "dev-ip");
        fl->addWidget(ipL);
        grid->addWidget(f, i / 2, i % 2);
    }
    dl->addLayout(grid);
    top->addWidget(devCard, 1);

    auto* motorCard = new QFrame;
    motorCard->setProperty("class", "card");
    motorCard->setFixedWidth(420);
    auto* ml = new QVBoxLayout(motorCard);
    auto* t2 = new QLabel("电机实时仪表（心跳仿真）");
    t2->setProperty("class", "card-title");
    ml->addWidget(t2);
    auto* mGrid = new QGridLayout;
    mGrid->setSpacing(8);
    const char* keys[6] = {"voltage", "current", "pwm", "rpm", "temp", "freq"};
    const char* names[6] = {"电压", "电流", "PWM", "转速", "温度", "频率"};
    for (int i = 0; i < 6; ++i) {
        auto* f = new QFrame;
        f->setProperty("class", "meter");
        auto* fl = new QVBoxLayout(f);
        fl->setSpacing(0);
        auto* kl = new QLabel(QString::fromUtf8(names[i]));
        kl->setProperty("class", "meter-k");
        auto* vl = new QLabel;
        vl->setProperty("class", "meter-v");
        vl->setAlignment(Qt::AlignCenter);
        meterVal_[i] = vl;
        fl->addWidget(kl);
        fl->addWidget(vl);
        mGrid->addWidget(f, i / 3, i % 3);
    }
    ml->addLayout(mGrid);
    auto* pwmRow = new QHBoxLayout;
    pwmRow->addWidget(new QLabel("手动 PWM:"));
    auto* pwmIn = new QLineEdit; pwmIn->setPlaceholderText("PWM %");
    pwmIn->setProperty("class", "input");
    pwmIn->setFixedWidth(70);
    auto* pwmBtn = new QPushButton("下发");
    auto* pwmStop = new QPushButton("停止");
    pwmBtn->setProperty("class", "btn");
    pwmStop->setProperty("class", "btn warn");
    connect(pwmBtn, &QPushButton::clicked, this, [this, pwmIn] {
        ctrl_->handleCmd("pwm", pwmIn->text());
    });
    connect(pwmStop, &QPushButton::clicked, this,
            [this] { ctrl_->handleCmd("pwm_stop"); });
    pwmRow->addWidget(pwmIn);
    pwmRow->addWidget(pwmBtn);
    pwmRow->addWidget(pwmStop);
    pwmRow->addStretch();
    ml->addLayout(pwmRow);
    top->addWidget(motorCard);
    l->addLayout(top);

    auto* eventCard = new QFrame;
    eventCard->setProperty("class", "card");
    auto* el = new QVBoxLayout(eventCard);
    auto* t3 = new QLabel("最近事件流（订阅 device.* 广播）");
    t3->setProperty("class", "card-title");
    el->addWidget(t3);
    auto* flow = new QLabel;
    flow->setProperty("class", "event-flow");
    connect(app_, &wolif::hmi::AppModel::eventChanged, this, [this, flow] {
        flow->setText("→ " + app_->lastEvent + "\n（心跳 500ms 波动电机 · 3s 一次 device.state 广播）");
    });
    flow->setText("等待心跳广播…");
    el->addWidget(flow);
    l->addWidget(eventCard);
    return page;
}

/* ================= P3 工艺编排 ================= */

QWidget* MainWindow::buildP3() {
    auto* page = new QWidget;
    auto* l = new QHBoxLayout(page);
    l->setContentsMargins(16, 16, 16, 16);
    l->setSpacing(12);

    auto* leftCard = new QFrame;
    leftCard->setProperty("class", "card");
    auto* ll = new QVBoxLayout(leftCard);
    auto* t1 = new QLabel("工艺步骤表（Model=RecipeModel · 点选/排序）");
    t1->setProperty("class", "card-title");
    ll->addWidget(t1);
    stepList_ = new QListWidget;
    stepList_->setProperty("class", "step-list");
    connect(stepList_, &QListWidget::currentRowChanged, this, [this](int i) {
        ctrl_->handleCmd("flow_sel", QString::number(i));
    });
    ll->addWidget(stepList_, 1);
    l->addWidget(leftCard, 1);

    auto* rightCard = new QFrame;
    rightCard->setProperty("class", "card");
    rightCard->setFixedWidth(330);
    // === Device Method Tree (left sidebar) ===
    auto* devTreeCard = new QFrame;
    devTreeCard->setFrameShape(QFrame::StyledPanel);
    auto* devTreeL = new QVBoxLayout(devTreeCard);
    devTreeL->setContentsMargins(8,8,8,8);

    auto* devTitle = new QLabel("设备方法");
    devTitle->setStyleSheet("font-weight: bold; font-size: 14px;");
    devTreeL->addWidget(devTitle);

    // Device method tree panel
    auto* devPanel = new QWidget;
    auto* devLayout = new QVBoxLayout(devPanel);
    devLayout->setContentsMargins(8, 8, 8, 8);
    devLayout->setSpacing(6);

    // Title
    auto* devTreeTitle = new QLabel("设备方法树");
    devTitle->setStyleSheet("font-weight:600; font-size:14px; color:#1A1B1C; padding:4px 0;");
    devLayout->addWidget(devTreeTitle);

    // Tree widget
    auto* devTree = new QTreeWidget;
    devTree->setHeaderHidden(true);
    devTree->setMaximumWidth(280);
    devTree->setMinimumWidth(220);
    devTree->setStyleSheet(R"(
        QTreeWidget {
            border: 1px solid #E4E3DD;
            border-radius: 8px;
            background: white;
            padding: 6px;
            font-size: 13px;
        }
        QTreeWidget::item {
            padding: 4px 2px;
        }
        QTreeWidget::item:has-children {
            font-weight: 600;
            color: #2B6CB0;
        }
        QTreeWidget::item:selected {
            background: #EBF8FF;
            color: #2B6CB0;
            border-radius: 4px;
        }
    )");
    g_devTreeRef = devTree;

    // Pull all methods from MethodRegistry
    auto& reg = wolif::meta::MethodRegistry::instance();
    auto allMethods = reg.all_methods();
    std::cout << "[UI] Building device tree with " << allMethods.size() << " methods" << std::endl;

    QMap<QString, QTreeWidgetItem*> deviceItems;
    int methodCount = 0;
    for (const auto& meta : allMethods) {
        size_t dot1 = meta.find('.');
        if (dot1 == std::string::npos) continue;

        QString dev = QString::fromStdString(meta.substr(0, dot1));
        QString method = QString::fromStdString(meta.substr(dot1 + 1));

        QTreeWidgetItem* devItem = deviceItems.value(dev, nullptr);
        if (!devItem) {
            devItem = new QTreeWidgetItem(devTree, {dev.toUpper()});
            devItem->setIcon(0, style()->standardIcon(QStyle::SP_DriveHDIcon));
            deviceItems[dev] = devItem;
            devTree->expandItem(devItem);
        }
        auto* methodItem = new QTreeWidgetItem(devItem, {method});
        methodItem->setForeground(0, QColor("#4A5568"));
        methodCount++;
    }
    devLayout->addWidget(devTree);

    // Bottom hint
    auto* devTreeHint = new QLabel(QString("共 %1 个方法").arg(methodCount));
    devTreeHint->setStyleSheet("font-size:11px; color:#718096; padding:2px 4px;");
    devTreeHint->setAlignment(Qt::AlignCenter);
    devLayout->addWidget(devTreeHint);

    // Double click to run method（flexiv.* 真执行；其他方法保持占位提示）
    QObject::connect(devTree, &QTreeWidget::itemDoubleClicked, [](QTreeWidgetItem* item, int column) {
        if (!item || item->childCount() != 0) return;  // it's a method, not a device
        const QString name = item->text(column);
        const QString full = item->parent()
                                 ? (item->parent()->text(0).toLower() + "." + name)
                                 : name;
        using Reg = wolif::meta::MethodRegistry;
        if (full == wolif::meta::kFlexivOpen) {
            bool ok = false;
            const QString v = QInputDialog::getText(
                nullptr, "打开非夕连接", "ip,port（默认 192.168.2.100,502）:",
                QLineEdit::Normal, "192.168.2.100,502", &ok);
            if (!ok) return;
            auto fn = Reg::instance().look_up<int(std::string, int)>(wolif::meta::kFlexivOpen);
            if (!fn) { QMessageBox::information(nullptr, "执行", "flexiv.open.connection 未注册（设备离线？）"); return; }
            const QStringList sp = v.split(',');
            const int rc = fn(sp.value(0).toStdString(), sp.value(1).toInt());
            QMessageBox::information(nullptr, "执行",
                rc == 0 ? "✅ 连接成功" : QString("❌ 连接失败 rc=%1").arg(rc));
            return;
        }
        if (full == wolif::meta::kFlexivClose) {
            auto fn = Reg::instance().look_up<void()>(wolif::meta::kFlexivClose);
            if (!fn) { QMessageBox::information(nullptr, "执行", "flexiv.close.connection 未注册"); return; }
            fn();
            QMessageBox::information(nullptr, "执行", "✅ 已关闭 Modbus 连接");
            return;
        }
        if (full == wolif::meta::kFlexivMove) {
            bool ok = false;
            const QString v = QInputDialog::getText(
                nullptr, "走点位", "P1x,P1y,P1z,P2x,P2y,P2z (mm, 逗号分隔):",
                QLineEdit::Normal, "0,0,0,10,0,0", &ok);
            if (!ok) return;
            const QStringList sp = v.split(',');
            if (sp.size() != 6) { QMessageBox::information(nullptr, "执行", "需要 6 个数值（P1x,P1y,P1z,P2x,P2y,P2z）"); return; }
            std::vector<double> p1, p2;
            for (int i = 0; i < 3; ++i) p1.push_back(sp[i].toDouble());
            for (int i = 3; i < 6; ++i) p2.push_back(sp[i].toDouble());
            auto fn = Reg::instance().look_up<int(const std::vector<double>&,
                                                  const std::vector<double>&)>(
                wolif::meta::kFlexivMove);
            if (!fn) { QMessageBox::information(nullptr, "执行", "flexiv.move.robot 未注册"); return; }
            const int rc = fn(p1, p2);
            QMessageBox::information(nullptr, "执行",
                rc == 0 ? "✅ 已下发目标点位（寄存器 144）"
                        : QString("❌ 下发失败 rc=%1（-1=未连接 -2=参数错 -3=写寄存器失败）").arg(rc));
            return;
        }
        if (full == wolif::meta::kFlexivReadPos) {
            auto fn = Reg::instance().look_up<std::vector<double>()>(wolif::meta::kFlexivReadPos);
            if (!fn) { QMessageBox::information(nullptr, "执行", "flexiv.read.position 未注册"); return; }
            const auto pos = fn();
            if (pos.size() < 3) { QMessageBox::information(nullptr, "执行", "❌ 读点位失败（未连接或读取失败）"); return; }
            QMessageBox::information(nullptr, "执行",
                QString("✅ 当前末端位置 x=%1  y=%2  z=%3 (mm)")
                    .arg(pos[0], 0, 'f', 3).arg(pos[1], 0, 'f', 3).arg(pos[2], 0, 'f', 3));
            return;
        }
        // 其他方法：原占位提示
        bool ok;
        QString val = QInputDialog::getText(nullptr, "执行方法",
            name + " (输入参数值):", QLineEdit::Normal, "0", &ok);
        if (ok) {
            QMessageBox::information(nullptr, "执行",
                "调用: " + name + "(" + val + ")\n(stub 模式下模拟成功)");
        }
    });

    devTreeL->addWidget(devTree);

    auto* rl = new QVBoxLayout(rightCard);
    auto* t2 = new QLabel("步骤编辑表单");
    t2->setProperty("class", "card-title");
    rl->addWidget(t2);
    auto* form = new QFormLayout;
    stepName_ = new QLineEdit;
    stepData_ = new QLineEdit;
    auto* unitSel = new QComboBox;
    {
        // Populate unit dropdown from ProcessUnitFactory (single source of truth).
        auto& f = wolif::process::ProcessUnitFactory::Instance();
        auto all = f.ListAll();
        for (const auto& [id, name] : all) {
            unitSel->addItem(QString::fromStdString(id) + " · " + QString::fromStdString(name),
                             QString::fromStdString(id));
        }
    }
    form->addRow("步骤名称", stepName_);
    form->addRow("工艺单元（元名枚举）", unitSel);
    form->addRow("数据", stepData_);
    rl->addLayout(form);

    auto* btnRow = new QHBoxLayout;
    auto* upBtn = new QPushButton("↑ 上移");
    auto* downBtn = new QPushButton("↓ 下移");
    auto* delBtn = new QPushButton("删除");
    upBtn->setProperty("class", "btn");
    downBtn->setProperty("class", "btn");
    delBtn->setProperty("class", "btn danger");
    connect(upBtn, &QPushButton::clicked, this, [this] { ctrl_->handleCmd("flow_move", "-1"); });
    connect(downBtn, &QPushButton::clicked, this, [this] { ctrl_->handleCmd("flow_move", "1"); });
    connect(delBtn, &QPushButton::clicked, this, [this] { ctrl_->handleCmd("flow_del"); });
    btnRow->addWidget(upBtn);
    btnRow->addWidget(downBtn);
    btnRow->addWidget(delBtn);
    rl->addLayout(btnRow);

    auto* saveBtn = new QPushButton("保存工艺（事务提交）");
    saveBtn->setProperty("class", "btn primary");
    connect(saveBtn, &QPushButton::clicked, this, [this] {
        ctrl_->handleCmd("flow_save", stepName_->text() + "|" + stepData_->text());
    });
    rl->addWidget(saveBtn);
    l->addWidget(rightCard);
    return page;
}

/* ================= P4 刀库管理 ================= */

QWidget* MainWindow::buildP4() {
    auto* page = new QWidget;
    auto* l = new QHBoxLayout(page);
    l->setContentsMargins(16, 16, 16, 16);
    l->setSpacing(12);

    auto* leftCard = new QFrame;
    leftCard->setProperty("class", "card");
    auto* ll = new QVBoxLayout(leftCard);
    auto* t1 = new QLabel("刀位网格（Model=ToolRackModel）");
    t1->setProperty("class", "card-title");
    ll->addWidget(t1);

    auto* zone1 = new QLabel("切割区 CUT");
    zone1->setProperty("class", "zone-title");
    ll->addWidget(zone1);
    auto* grid = new QGridLayout;
    grid->setSpacing(8);
    for (int i = 0; i < 24; ++i) {
        auto* b = new QPushButton(QString::number(i + 1));
        b->setProperty("class", "tcell empty");
        b->setFixedHeight(46);
        b->setCheckable(true);
        connect(b, &QPushButton::clicked, this, [this, i] {
            ctrl_->handleCmd("tool_sel", QString::number(i));
        });
        toolCells_ << b;
        grid->addWidget(b, i / 6, i % 6);
        if (i == 11) {
            ll->addLayout(grid);
            auto* zone2 = new QLabel("打磨区 GRIND");
            zone2->setProperty("class", "zone-title");
            ll->addWidget(zone2);
            grid = new QGridLayout;
            grid->setSpacing(8);
        }
    }
    ll->addLayout(grid);
    auto* legend = new QLabel("■ 在位   ■ 异常刀   ■ 需更换   □ 空位");
    legend->setProperty("class", "legend");
    ll->addWidget(legend);
    l->addWidget(leftCard, 1);

    auto* rightCard = new QFrame;
    rightCard->setProperty("class", "card");
    rightCard->setFixedWidth(320);
    // === Device Method Tree (left sidebar) ===
    auto* devTreeCard = new QFrame;
    devTreeCard->setFrameShape(QFrame::StyledPanel);
    auto* devTreeL = new QVBoxLayout(devTreeCard);
    devTreeL->setContentsMargins(8,8,8,8);

    auto* devTitle = new QLabel("设备方法");
    devTitle->setStyleSheet("font-weight: bold; font-size: 14px;");
    devTreeL->addWidget(devTitle);

    // Device method tree panel
    auto* devPanel = new QWidget;
    auto* devLayout = new QVBoxLayout(devPanel);
    devLayout->setContentsMargins(8, 8, 8, 8);
    devLayout->setSpacing(6);

    // Title
    auto* devTreeTitle = new QLabel("设备方法树");
    devTitle->setStyleSheet("font-weight:600; font-size:14px; color:#1A1B1C; padding:4px 0;");
    devLayout->addWidget(devTreeTitle);

    // Tree widget
    auto* devTree = new QTreeWidget;
    devTree->setHeaderHidden(true);
    devTree->setMaximumWidth(280);
    devTree->setMinimumWidth(220);
    devTree->setStyleSheet(R"(
        QTreeWidget {
            border: 1px solid #E4E3DD;
            border-radius: 8px;
            background: white;
            padding: 6px;
            font-size: 13px;
        }
        QTreeWidget::item {
            padding: 4px 2px;
        }
        QTreeWidget::item:has-children {
            font-weight: 600;
            color: #2B6CB0;
        }
        QTreeWidget::item:selected {
            background: #EBF8FF;
            color: #2B6CB0;
            border-radius: 4px;
        }
    )");
    g_devTreeRef = devTree;

    // Pull all methods from MethodRegistry
    auto& reg = wolif::meta::MethodRegistry::instance();
    auto allMethods = reg.all_methods();
    std::cout << "[UI] Building device tree with " << allMethods.size() << " methods" << std::endl;

    QMap<QString, QTreeWidgetItem*> deviceItems;
    int methodCount = 0;
    for (const auto& meta : allMethods) {
        size_t dot1 = meta.find('.');
        if (dot1 == std::string::npos) continue;

        QString dev = QString::fromStdString(meta.substr(0, dot1));
        QString method = QString::fromStdString(meta.substr(dot1 + 1));

        QTreeWidgetItem* devItem = deviceItems.value(dev, nullptr);
        if (!devItem) {
            devItem = new QTreeWidgetItem(devTree, {dev.toUpper()});
            devItem->setIcon(0, style()->standardIcon(QStyle::SP_DriveHDIcon));
            deviceItems[dev] = devItem;
            devTree->expandItem(devItem);
        }
        auto* methodItem = new QTreeWidgetItem(devItem, {method});
        methodItem->setForeground(0, QColor("#4A5568"));
        methodCount++;
    }
    devLayout->addWidget(devTree);

    // Bottom hint
    auto* devTreeHint = new QLabel(QString("共 %1 个方法").arg(methodCount));
    devTreeHint->setStyleSheet("font-size:11px; color:#718096; padding:2px 4px;");
    devTreeHint->setAlignment(Qt::AlignCenter);
    devLayout->addWidget(devTreeHint);

    // Double click to run method（flexiv.* 真执行；其他方法保持占位提示）
    QObject::connect(devTree, &QTreeWidget::itemDoubleClicked, [](QTreeWidgetItem* item, int column) {
        if (!item || item->childCount() != 0) return;  // it's a method, not a device
        const QString name = item->text(column);
        const QString full = item->parent()
                                 ? (item->parent()->text(0).toLower() + "." + name)
                                 : name;
        using Reg = wolif::meta::MethodRegistry;
        if (full == wolif::meta::kFlexivOpen) {
            bool ok = false;
            const QString v = QInputDialog::getText(
                nullptr, "打开非夕连接", "ip,port（默认 192.168.2.100,502）:",
                QLineEdit::Normal, "192.168.2.100,502", &ok);
            if (!ok) return;
            auto fn = Reg::instance().look_up<int(std::string, int)>(wolif::meta::kFlexivOpen);
            if (!fn) { QMessageBox::information(nullptr, "执行", "flexiv.open.connection 未注册（设备离线？）"); return; }
            const QStringList sp = v.split(',');
            const int rc = fn(sp.value(0).toStdString(), sp.value(1).toInt());
            QMessageBox::information(nullptr, "执行",
                rc == 0 ? "✅ 连接成功" : QString("❌ 连接失败 rc=%1").arg(rc));
            return;
        }
        if (full == wolif::meta::kFlexivClose) {
            auto fn = Reg::instance().look_up<void()>(wolif::meta::kFlexivClose);
            if (!fn) { QMessageBox::information(nullptr, "执行", "flexiv.close.connection 未注册"); return; }
            fn();
            QMessageBox::information(nullptr, "执行", "✅ 已关闭 Modbus 连接");
            return;
        }
        if (full == wolif::meta::kFlexivMove) {
            bool ok = false;
            const QString v = QInputDialog::getText(
                nullptr, "走点位", "P1x,P1y,P1z,P2x,P2y,P2z (mm, 逗号分隔):",
                QLineEdit::Normal, "0,0,0,10,0,0", &ok);
            if (!ok) return;
            const QStringList sp = v.split(',');
            if (sp.size() != 6) { QMessageBox::information(nullptr, "执行", "需要 6 个数值（P1x,P1y,P1z,P2x,P2y,P2z）"); return; }
            std::vector<double> p1, p2;
            for (int i = 0; i < 3; ++i) p1.push_back(sp[i].toDouble());
            for (int i = 3; i < 6; ++i) p2.push_back(sp[i].toDouble());
            auto fn = Reg::instance().look_up<int(const std::vector<double>&,
                                                  const std::vector<double>&)>(
                wolif::meta::kFlexivMove);
            if (!fn) { QMessageBox::information(nullptr, "执行", "flexiv.move.robot 未注册"); return; }
            const int rc = fn(p1, p2);
            QMessageBox::information(nullptr, "执行",
                rc == 0 ? "✅ 已下发目标点位（寄存器 144）"
                        : QString("❌ 下发失败 rc=%1（-1=未连接 -2=参数错 -3=写寄存器失败）").arg(rc));
            return;
        }
        if (full == wolif::meta::kFlexivReadPos) {
            auto fn = Reg::instance().look_up<std::vector<double>()>(wolif::meta::kFlexivReadPos);
            if (!fn) { QMessageBox::information(nullptr, "执行", "flexiv.read.position 未注册"); return; }
            const auto pos = fn();
            if (pos.size() < 3) { QMessageBox::information(nullptr, "执行", "❌ 读点位失败（未连接或读取失败）"); return; }
            QMessageBox::information(nullptr, "执行",
                QString("✅ 当前末端位置 x=%1  y=%2  z=%3 (mm)")
                    .arg(pos[0], 0, 'f', 3).arg(pos[1], 0, 'f', 3).arg(pos[2], 0, 'f', 3));
            return;
        }
        // 其他方法：原占位提示
        bool ok;
        QString val = QInputDialog::getText(nullptr, "执行方法",
            name + " (输入参数值):", QLineEdit::Normal, "0", &ok);
        if (ok) {
            QMessageBox::information(nullptr, "执行",
                "调用: " + name + "(" + val + ")\n(stub 模式下模拟成功)");
        }
    });

    devTreeL->addWidget(devTree);

    auto* rl = new QVBoxLayout(rightCard);
    auto* t2 = new QLabel("选中刀位详情");
    t2->setProperty("class", "card-title");
    rl->addWidget(t2);
    toolDetail_ = new QLabel;
    toolDetail_->setProperty("class", "detail");
    toolDetail_->setWordWrap(true);
    rl->addWidget(toolDetail_);

    auto* btnRow = new QHBoxLayout;
    auto* inBtn = new QPushButton("入库");
    auto* outBtn = new QPushButton("出库");
    inBtn->setProperty("class", "btn ok");
    outBtn->setProperty("class", "btn warn");
    connect(inBtn, &QPushButton::clicked, this, [this] { ctrl_->handleCmd("tool_in"); });
    connect(outBtn, &QPushButton::clicked, this, [this] { ctrl_->handleCmd("tool_out"); });
    btnRow->addWidget(inBtn);
    btnRow->addWidget(outBtn);
    rl->addLayout(btnRow);

    auto* allBtn = new QPushButton("全部入库");
    allBtn->setProperty("class", "btn");
    connect(allBtn, &QPushButton::clicked, this, [this] { ctrl_->handleCmd("tool_allin"); });
    rl->addWidget(allBtn);
    l->addWidget(rightCard);
    return page;
}

/* ================= P5 参数配置 ================= */

QWidget* MainWindow::buildP5() {
    auto* page = new QWidget;
    auto* l = new QHBoxLayout(page);
    l->setContentsMargins(16, 16, 16, 16);
    l->setSpacing(12);

    auto* navCard = new QFrame;
    navCard->setProperty("class", "card");
    navCard->setFixedWidth(200);
    auto* nl = new QVBoxLayout(navCard);
    const QStringList groups = {"网络连接", "工艺参数", "定位/容量"};
    for (int i = 0; i < groups.size(); ++i) {
        auto* b = new QPushButton(groups[i]);
        b->setProperty("class", i == 0 ? "param-nav on" : "param-nav");
        b->setCheckable(true);
        paramNavBtns_ << b;
        connect(b, &QPushButton::clicked, this, [this, i] {
            if (paramStack_) paramStack_->setCurrentIndex(i);
            for (int j = 0; j < paramNavBtns_.size(); ++j) {
                paramNavBtns_[j]->setProperty("class", j == i ? "param-nav on" : "param-nav");
                paramNavBtns_[j]->style()->unpolish(paramNavBtns_[j]);
                paramNavBtns_[j]->style()->polish(paramNavBtns_[j]);
            }
        });
        nl->addWidget(b);
    }
    nl->addStretch();
    l->addWidget(navCard);

    auto* formCard = new QFrame;
    formCard->setProperty("class", "card");
    auto* fl = new QVBoxLayout(formCard);
    paramStack_ = new QStackedWidget;

    // Three groups of fields. Values are filled later by onConfigSnapshot().
    struct Field { const char* key; const char* label; };
    const Field net[] = {
        {"plc.ip",   "PLC IP"},
        {"plc.port", "PLC Port"},
        {"flexiv.ip","非夕 IP"},
        {"flexiv.port","非夕 Port"},
        {"srlink.ip","线扫 IP"},
        {"srlink.port","线扫 Port"},
    };
    const Field proc[] = {
        {"grind.ip", "打磨 IP"},
        {"grind.port","打磨 Port"},
        {"grind.pwm","打磨 PWM"},
        {"grind.program_num","打磨程序号"},
        {"cut.ip",   "切割 IP"},
        {"cut.port", "切割 Port"},
        {"cut.program_num","切割程序号"},
    };
    const Field loc[] = {
        {"localization.timeout_ms","定位超时(ms)"},
        {"localization.settle_ms", "定位稳定(ms)"},
        {"localization.max_iter",  "最大迭代"},
        {"localization.accuracy",  "精度(mm)"},
        {"capacity.tool_slots",    "刀库容量"},
        {"capacity.max_pieces",    "最大件数"},
        {"common.timeout_ms",      "通用超时(ms)"},
        {"common.settle_ms",       "通用稳定(ms)"},
    };

    auto mkGroup = [&](const Field* fields, int n) {
        auto* w = new QWidget;
        auto* vl = new QVBoxLayout(w);
        auto* form = new QFormLayout;
        for (int i = 0; i < n; ++i) {
            auto* e = new QLineEdit;
            e->setProperty("class", "input");
            e->setPlaceholderText(QString::fromUtf8(fields[i].label));
            form->addRow(QString::fromUtf8(fields[i].label), e);
            paramEdits_[QString::fromUtf8(fields[i].key)] = e;
            paramOrder_ << QString::fromUtf8(fields[i].key);
        }
        vl->addLayout(form);
        vl->addStretch();
        return w;
    };
    paramStack_->addWidget(mkGroup(net,  sizeof(net)/sizeof(net[0])));
    paramStack_->addWidget(mkGroup(proc, sizeof(proc)/sizeof(proc[0])));
    paramStack_->addWidget(mkGroup(loc,  sizeof(loc)/sizeof(loc[0])));
    fl->addWidget(paramStack_);

    auto* btnRow = new QHBoxLayout;
    btnRow->addStretch();
    auto* reloadBtn = new QPushButton("重新读取");
    auto* saveBtn = new QPushButton("保存");
    reloadBtn->setProperty("class", "btn");
    saveBtn->setProperty("class", "btn primary");
    connect(reloadBtn, &QPushButton::clicked, this, [this] {
        ctrl_->handleCmd("config_read");
    });
    connect(saveBtn, &QPushButton::clicked, this, [this] {
        // Collect all fields into a flat JSON object and publish via bus.
        QJsonObject jo;
        for (auto it = paramEdits_.begin(); it != paramEdits_.end(); ++it) {
            const QString v = it.value()->text().trimmed();
            if (v.isEmpty()) continue;
            bool isNum = false;
            (void)v.toDouble(&isNum);
            if (isNum) jo[it.key()] = v.toDouble();
            else       jo[it.key()] = v;
        }
        QJsonDocument doc(jo);
        ctrl_->handleCmd("config_save", QString::fromUtf8(doc.toJson(QJsonDocument::Compact)));
    });
    btnRow->addWidget(reloadBtn);
    btnRow->addWidget(saveBtn);
    fl->addLayout(btnRow);
    l->addWidget(formCard, 1);
    return page;
}

void MainWindow::onConfigSnapshot(const QString& json) {
    QJsonParseError err;
    QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return;
    QJsonObject jo = doc.object();
    auto gs = [&](const QString& k, const QString& def = QString()) {
        return jo.contains(k) ? jo.value(k).toVariant().toString() : def;
    };
    for (auto it = paramEdits_.begin(); it != paramEdits_.end(); ++it) {
        if (jo.contains(it.key())) {
            it.value()->setText(jo.value(it.key()).toVariant().toString());
        }
    }
    // P7 snapshot labels
    if (snapDevLabels_[0]) {
        snapDevLabels_[0]->setText(QString::fromUtf8("线扫相机: %1").arg(gs("srlink.ip")));
        snapDevLabels_[1]->setText(QString::fromUtf8("PLC: %1:%2").arg(gs("plc.ip"), gs("plc.port")));
        snapDevLabels_[2]->setText(QString::fromUtf8("非夕机器人: %1:%2").arg(gs("flexiv.ip"), gs("flexiv.port")));
        snapDevLabels_[3]->setText(QString::fromUtf8("打磨/切割: %1:%2").arg(gs("grind.ip"), gs("grind.port")));
    }
    if (snapVisLabels_[0]) {
        snapVisLabels_[0]->setText(QString::fromUtf8("定位超时: %1 ms").arg(gs("localization.timeout_ms")));
        snapVisLabels_[1]->setText(QString::fromUtf8("定位稳定: %1 ms").arg(gs("localization.settle_ms")));
        snapVisLabels_[2]->setText(QString::fromUtf8("最大迭代: %1").arg(gs("localization.max_iter")));
        snapVisLabels_[3]->setText(QString::fromUtf8("精度: %1 mm").arg(gs("localization.accuracy")));
    }
    if (snapProcLabels_[0]) {
        snapProcLabels_[0]->setText(QString::fromUtf8("刀库容量: %1").arg(gs("capacity.tool_slots")));
        snapProcLabels_[1]->setText(QString::fromUtf8("最大件数: %1").arg(gs("capacity.max_pieces")));
        snapProcLabels_[2]->setText(QString::fromUtf8("打磨 PWM: %1").arg(gs("grind.pwm")));
        snapProcLabels_[3]->setText(QString::fromUtf8("通用超时: %1 ms").arg(gs("common.timeout_ms")));
    }
}

/* ================= P6 轨迹管理 ================= */

QWidget* MainWindow::buildP6() {
    auto* page = new QWidget;
    auto* l = new QHBoxLayout(page);
    l->setContentsMargins(16, 16, 16, 16);
    l->setSpacing(12);

    auto* leftCard = new QFrame;
    leftCard->setProperty("class", "card");
    leftCard->setFixedWidth(230);
    auto* ll = new QVBoxLayout(leftCard);
    auto* t1 = new QLabel("轨迹列表（Model=TrajectoryModel）");
    t1->setProperty("class", "card-title");
    ll->addWidget(t1);
    trajList_ = new QListWidget;
    trajList_->setProperty("class", "traj-list");
    connect(trajList_, &QListWidget::currentRowChanged, this, [this](int i) {
        ctrl_->handleCmd("traj_sel", QString::number(i));
    });
    ll->addWidget(trajList_, 1);
    l->addWidget(leftCard);

    auto* rightCard = new QFrame;
    rightCard->setProperty("class", "card");
    // === Device Method Tree (left sidebar) ===
    auto* devTreeCard = new QFrame;
    devTreeCard->setFrameShape(QFrame::StyledPanel);
    auto* devTreeL = new QVBoxLayout(devTreeCard);
    devTreeL->setContentsMargins(8,8,8,8);

    auto* devTitle = new QLabel("设备方法");
    devTitle->setStyleSheet("font-weight: bold; font-size: 14px;");
    devTreeL->addWidget(devTitle);

    // Device method tree panel
    auto* devPanel = new QWidget;
    auto* devLayout = new QVBoxLayout(devPanel);
    devLayout->setContentsMargins(8, 8, 8, 8);
    devLayout->setSpacing(6);

    // Title
    auto* devTreeTitle = new QLabel("设备方法树");
    devTitle->setStyleSheet("font-weight:600; font-size:14px; color:#1A1B1C; padding:4px 0;");
    devLayout->addWidget(devTreeTitle);

    // Tree widget
    auto* devTree = new QTreeWidget;
    devTree->setHeaderHidden(true);
    devTree->setMaximumWidth(280);
    devTree->setMinimumWidth(220);
    devTree->setStyleSheet(R"(
        QTreeWidget {
            border: 1px solid #E4E3DD;
            border-radius: 8px;
            background: white;
            padding: 6px;
            font-size: 13px;
        }
        QTreeWidget::item {
            padding: 4px 2px;
        }
        QTreeWidget::item:has-children {
            font-weight: 600;
            color: #2B6CB0;
        }
        QTreeWidget::item:selected {
            background: #EBF8FF;
            color: #2B6CB0;
            border-radius: 4px;
        }
    )");
    g_devTreeRef = devTree;

    // Pull all methods from MethodRegistry
    auto& reg = wolif::meta::MethodRegistry::instance();
    auto allMethods = reg.all_methods();
    std::cout << "[UI] Building device tree with " << allMethods.size() << " methods" << std::endl;

    QMap<QString, QTreeWidgetItem*> deviceItems;
    int methodCount = 0;
    for (const auto& meta : allMethods) {
        size_t dot1 = meta.find('.');
        if (dot1 == std::string::npos) continue;

        QString dev = QString::fromStdString(meta.substr(0, dot1));
        QString method = QString::fromStdString(meta.substr(dot1 + 1));

        QTreeWidgetItem* devItem = deviceItems.value(dev, nullptr);
        if (!devItem) {
            devItem = new QTreeWidgetItem(devTree, {dev.toUpper()});
            devItem->setIcon(0, style()->standardIcon(QStyle::SP_DriveHDIcon));
            deviceItems[dev] = devItem;
            devTree->expandItem(devItem);
        }
        auto* methodItem = new QTreeWidgetItem(devItem, {method});
        methodItem->setForeground(0, QColor("#4A5568"));
        methodCount++;
    }
    devLayout->addWidget(devTree);

    // Bottom hint
    auto* devTreeHint = new QLabel(QString("共 %1 个方法").arg(methodCount));
    devTreeHint->setStyleSheet("font-size:11px; color:#718096; padding:2px 4px;");
    devTreeHint->setAlignment(Qt::AlignCenter);
    devLayout->addWidget(devTreeHint);

    // Double click to run method（flexiv.* 真执行；其他方法保持占位提示）
    QObject::connect(devTree, &QTreeWidget::itemDoubleClicked, [](QTreeWidgetItem* item, int column) {
        if (!item || item->childCount() != 0) return;  // it's a method, not a device
        const QString name = item->text(column);
        const QString full = item->parent()
                                 ? (item->parent()->text(0).toLower() + "." + name)
                                 : name;
        using Reg = wolif::meta::MethodRegistry;
        if (full == wolif::meta::kFlexivOpen) {
            bool ok = false;
            const QString v = QInputDialog::getText(
                nullptr, "打开非夕连接", "ip,port（默认 192.168.2.100,502）:",
                QLineEdit::Normal, "192.168.2.100,502", &ok);
            if (!ok) return;
            auto fn = Reg::instance().look_up<int(std::string, int)>(wolif::meta::kFlexivOpen);
            if (!fn) { QMessageBox::information(nullptr, "执行", "flexiv.open.connection 未注册（设备离线？）"); return; }
            const QStringList sp = v.split(',');
            const int rc = fn(sp.value(0).toStdString(), sp.value(1).toInt());
            QMessageBox::information(nullptr, "执行",
                rc == 0 ? "✅ 连接成功" : QString("❌ 连接失败 rc=%1").arg(rc));
            return;
        }
        if (full == wolif::meta::kFlexivClose) {
            auto fn = Reg::instance().look_up<void()>(wolif::meta::kFlexivClose);
            if (!fn) { QMessageBox::information(nullptr, "执行", "flexiv.close.connection 未注册"); return; }
            fn();
            QMessageBox::information(nullptr, "执行", "✅ 已关闭 Modbus 连接");
            return;
        }
        if (full == wolif::meta::kFlexivMove) {
            bool ok = false;
            const QString v = QInputDialog::getText(
                nullptr, "走点位", "P1x,P1y,P1z,P2x,P2y,P2z (mm, 逗号分隔):",
                QLineEdit::Normal, "0,0,0,10,0,0", &ok);
            if (!ok) return;
            const QStringList sp = v.split(',');
            if (sp.size() != 6) { QMessageBox::information(nullptr, "执行", "需要 6 个数值（P1x,P1y,P1z,P2x,P2y,P2z）"); return; }
            std::vector<double> p1, p2;
            for (int i = 0; i < 3; ++i) p1.push_back(sp[i].toDouble());
            for (int i = 3; i < 6; ++i) p2.push_back(sp[i].toDouble());
            auto fn = Reg::instance().look_up<int(const std::vector<double>&,
                                                  const std::vector<double>&)>(
                wolif::meta::kFlexivMove);
            if (!fn) { QMessageBox::information(nullptr, "执行", "flexiv.move.robot 未注册"); return; }
            const int rc = fn(p1, p2);
            QMessageBox::information(nullptr, "执行",
                rc == 0 ? "✅ 已下发目标点位（寄存器 144）"
                        : QString("❌ 下发失败 rc=%1（-1=未连接 -2=参数错 -3=写寄存器失败）").arg(rc));
            return;
        }
        if (full == wolif::meta::kFlexivReadPos) {
            auto fn = Reg::instance().look_up<std::vector<double>()>(wolif::meta::kFlexivReadPos);
            if (!fn) { QMessageBox::information(nullptr, "执行", "flexiv.read.position 未注册"); return; }
            const auto pos = fn();
            if (pos.size() < 3) { QMessageBox::information(nullptr, "执行", "❌ 读点位失败（未连接或读取失败）"); return; }
            QMessageBox::information(nullptr, "执行",
                QString("✅ 当前末端位置 x=%1  y=%2  z=%3 (mm)")
                    .arg(pos[0], 0, 'f', 3).arg(pos[1], 0, 'f', 3).arg(pos[2], 0, 'f', 3));
            return;
        }
        // 其他方法：原占位提示
        bool ok;
        QString val = QInputDialog::getText(nullptr, "执行方法",
            name + " (输入参数值):", QLineEdit::Normal, "0", &ok);
        if (ok) {
            QMessageBox::information(nullptr, "执行",
                "调用: " + name + "(" + val + ")\n(stub 模式下模拟成功)");
        }
    });

    devTreeL->addWidget(devTree);

    auto* rl = new QVBoxLayout(rightCard);
    auto* t2 = new QLabel("2D 轨迹预览");
    t2->setProperty("class", "card-title");
    rl->addWidget(t2);
    trajView_ = new TrajectoryWidget;
    trajView_->setProperty("class", "traj-canvas");
    rl->addWidget(trajView_, 1);
    trajHint_ = new QLabel;
    trajHint_->setProperty("class", "hint");
    rl->addWidget(trajHint_);
    l->addWidget(rightCard, 1);
    return page;
}

/* ================= P7 日志中心 ================= */

QWidget* MainWindow::buildP7() {
    auto* page = new QWidget;
    auto* l = new QVBoxLayout(page);
    l->setContentsMargins(16, 16, 16, 16);
    l->setSpacing(12);

    auto* card = new QFrame;
    card->setProperty("class", "card");
    auto* cl = new QVBoxLayout(card);
    auto* t1 = new QLabel("日志流（Model=LogModel · 广播 sys.log）");
    t1->setProperty("class", "card-title");
    cl->addWidget(t1);

    auto* filterRow = new QHBoxLayout;
    const QStringList lvls = {"全部", "INFO", "WARN", "ERROR"};
    for (const auto& lv : lvls) {
        auto* b = new QPushButton(lv);
        b->setProperty("class", lv == "全部" ? "chip on" : "chip");
        b->setCheckable(true);
        filterBtns_ << b;
        connect(b, &QPushButton::clicked, this, [this, lv, b] {
            ctrl_->handleCmd("log_level", lv);
            for (auto* other : filterBtns_)
                other->setProperty("class", other == b ? "chip on" : "chip");
            for (auto* other : filterBtns_) {
                other->style()->unpolish(other);
                other->style()->polish(other);
            }
        });
        filterRow->addWidget(b);
    }
    filterRow->addStretch();
    auto* exportBtn = new QPushButton("导出");
    exportBtn->setProperty("class", "btn");
    connect(exportBtn, &QPushButton::clicked, this, [this] {
        app_->setLastEvent("日志已导出 ./log/export.log");
    });
    filterRow->addWidget(exportBtn);
    cl->addLayout(filterRow);

    logEdit_ = new QPlainTextEdit;
    logEdit_->setReadOnly(true);
    logEdit_->setProperty("class", "log-stream");
    cl->addWidget(logEdit_, 1);
    l->addWidget(card);
    return page;
}

/* ================= View 渲染（Model 信号驱动） ================= */

void MainWindow::onRoleChanged() {
    const bool eng = (app_->role == "工程师");
    roleOpBtn_->setProperty("class", eng ? "role-btn" : "role-btn on");
    roleEngBtn_->setProperty("class", eng ? "role-btn on" : "role-btn");
    for (auto* b : {roleOpBtn_, roleEngBtn_}) {
        b->style()->unpolish(b);
        b->style()->polish(b);
    }
    gRole_->setText("当前用户：" + app_->role);
    for (int i = 0; i < navList_->count(); ++i) {
        bool isEng = false;
        for (int p : kEngPages) if (p == i) isEng = true;
        navList_->item(i)->setHidden(!eng && isEng);
    }
    if (!eng) {
        int cur = stacked_->currentIndex();
        if (cur == 2 || cur == 4 || cur == 5 || cur == 6) stacked_->setCurrentIndex(0);
    }
}

void MainWindow::onRunStateChanged() {
    const bool running = app_->runState == wolif::hmi::AppModel::Running;
    const bool paused = app_->runState == wolif::hmi::AppModel::Paused;
    btnStart_->setEnabled(!running && !paused);
    btnPause_->setEnabled(running);
    btnResume_->setEnabled(paused);
    btnStop_->setEnabled(running || paused);
    runBadge_->setText(QString("● %1").arg(
        running ? "运行中" : paused ? "已暂停" : "待机"));
    runBadge_->setProperty("class", QString("badge %1").arg(
        running ? "running" : paused ? "paused" : "idle"));
    runBadge_->style()->unpolish(runBadge_);
    runBadge_->style()->polish(runBadge_);
    curState_->setText(QString("状态：%1").arg(
        running ? "运行中" : paused ? "已暂停" : "待机"));
    scState_->setText(running ? "运行中" : paused ? "已暂停" : "待机");
}

void MainWindow::onStepChanged() {
    progress_->setValue(app_->step);
    curStepIdx_->setText(QString("工艺步：%1").arg(app_->step));
    scStep_->setText(QString("%1/%2").arg(app_->step).arg(app_->totalSteps));
    gStep_->setText(QString("工艺步：%1/%2").arg(app_->step).arg(app_->totalSteps));
    curUnit_->setText("执行单元：" + app_->unit);
    scUnit_->setText(app_->unit);
}

void MainWindow::onEventChanged() {
    lastEventLabel_->setText("最近事件：" + app_->lastEvent);
}

void MainWindow::onRecipeListChanged() {
    stepList_->clear();
    for (int i = 0; i < recipe_->names.size(); ++i) {
        stepList_->addItem(QString("%1. %2  [%3]").arg(i + 1)
                               .arg(recipe_->names[i]).arg(recipe_->datas[i]));
    }
    stepList_->setCurrentRow(recipe_->selStep);
}

void MainWindow::onRecipeSelChanged(int index) {
    if (index < 0 || index >= recipe_->names.size()) return;
    stepList_->setCurrentRow(index);
    stepName_->setText(recipe_->names[index]);
    stepData_->setText(recipe_->datas[index]);
}

void MainWindow::renderToolCells() {
    for (int i = 0; i < 24; ++i) {
        const int st = rack_->state[i];
        const QString cls = st == wolif::hmi::ToolRackModel::Empty ? "tcell empty"
                          : st == wolif::hmi::ToolRackModel::In ? "tcell ok"
                          : st == wolif::hmi::ToolRackModel::Abnormal ? "tcell warn"
                          : "tcell err";
        toolCells_[i]->setProperty("class",
            (i == rack_->sel ? "tcell sel " : "") + cls);
        toolCells_[i]->setText(QString::number(i + 1));
        toolCells_[i]->style()->unpolish(toolCells_[i]);
        toolCells_[i]->style()->polish(toolCells_[i]);
    }
}

void MainWindow::renderDetail() {
    const int idx = rack_->sel;
    if (idx < 0) { toolDetail_->setText("未选中刀位"); return; }
    toolDetail_->setText(QString("刀位：%1\n区域：%2\n状态：%3")
        .arg(idx + 1)
        .arg(wolif::hmi::ToolRackModel::zoneName(idx))
        .arg(wolif::hmi::ToolRackModel::stateName(rack_->state[idx])));
}

void MainWindow::onToolSelChanged(int) {
    renderToolCells();
    renderDetail();
}

void MainWindow::onToolChanged() {
    renderToolCells();
    renderDetail();
}

void MainWindow::onDevChanged(int idx) {
    const int from = idx < 0 ? 0 : idx;
    const int to = idx < 0 ? 4 : idx + 1;
    for (int i = from; i < to && i < 4; ++i) {
        devState_[i]->setText(dev_->dev[i].state);
        devState_[i]->setProperty("class", "dev-state " + dev_->dev[i].cls);
        devState_[i]->style()->unpolish(devState_[i]);
        devState_[i]->style()->polish(devState_[i]);
    }
}

void MainWindow::onMotorChanged() {
    const double vals[6] = {dev_->voltage, dev_->current, dev_->pwm,
                            dev_->rpm, dev_->temp, dev_->freq};
    const char* fmt[6] = {"%1 V", "%1 A", "%1 %", "%1 RPM", "%1 ℃", "%1 Hz"};
    for (int i = 0; i < 6; ++i) {
        meterVal_[i]->setText(QString(fmt[i]).arg(vals[i], 0, 'f', i == 4 ? 1 : 0));
    }
}

void MainWindow::onTrajChanged(int index) {
    if (index < 0 || index >= traj_->names.size()) return;
    trajList_->setCurrentRow(index);
    QColor color(traj_->colorName);
    trajView_->setTrajectory(traj_->points, color);
    trajHint_->setText(QString("选中：%1 · %2 个轨迹点 · 蓝=起点 红=终点")
                           .arg(traj_->names[index])
                           .arg(traj_->points.size()));
}


void MainWindow::rebuildFlowChart(const QString& recipe) {
    // Clear existing layout
    QLayoutItem* child;
    while ((child = flowLayout_->takeAt(0)) != nullptr) {
        delete child->widget();
        delete child;
    }

    // Determine which units to show
    QList<int> showIndices;
    const char* unitNames[] = {"精定位", "粗定位", "旋转", "打磨", "切割", "换刀", "刀检", "翻面", "完工"};

    if (recipe.contains("打磨")) {
        showIndices = {3};  // only grind
    } else if (recipe.contains("切割")) {
        showIndices = {4};  // only cut
    } else if (recipe.contains("精定位")) {
        showIndices = {0};  // only precision
    } else if (recipe.contains("换刀")) {
        showIndices = {5};  // only tool_change
    } else if (recipe.contains("翻面")) {
        showIndices = {7};  // only flip_workpiece
    } else if (recipe.contains("完工")) {
        showIndices = {8};  // only finish_workpiece
    } else {
        showIndices = {0, 1, 2, 3, 4, 5, 6, 7, 8};  // full process
    }

    // Add stretch on left to center
    flowLayout_->addStretch();

    // Build boxes and arrows
    for (int i = 0; i < showIndices.size(); ++i) {
        int idx = showIndices[i];
        auto* lbl = new QLabel(unitNames[idx]);
        lbl->setAlignment(Qt::AlignCenter);
        lbl->setProperty("class", "unit-box");
        lbl->setMinimumHeight(40);
        flowLayout_->addWidget(lbl);
        unitLabels_[idx] = lbl;

        // Add arrow between boxes (not after last one)
        if (i < showIndices.size() - 1) {
            auto* arrow = new QLabel("→");
            arrow->setAlignment(Qt::AlignCenter);
            flowLayout_->addWidget(arrow);
        }
    }

    // Add stretch on right to center
    flowLayout_->addStretch();
}

void MainWindow::onCameraFrameChanged() {
    if (!cam_ || !camPreview_ || !cam_->hasFrame) return;
    const QImage& f = cam_->frame;

    // Compute scaled pixmap size (same logic as QLabel::scaled with KeepAspectRatio)
    const QSize avail = camPreview_->size();
    QSize scaled = f.size().scaled(avail, Qt::KeepAspectRatio);

    QPixmap pm = QPixmap::fromImage(f).scaled(scaled,
                                             Qt::KeepAspectRatio,
                                             Qt::SmoothTransformation);

    // Overlay detection boxes on the pixmap. Coordinates are in original image
    // space; scale them to the displayed pixmap space.
    QVector<wolif::hmi::Box> boxesCopy;
    {
        QMutexLocker locker(&cam_->boxesMutex_);
        boxesCopy = cam_->boxes;
    }
    if (!boxesCopy.isEmpty() && !pm.isNull()) {
        QPainter painter(&pm);
        painter.setPen(QPen(QColor(0, 255, 100), 2));
        const float sx = (float)pm.width()  / (float)f.width();
        const float sy = (float)pm.height() / (float)f.height();
        for (const auto& r : boxesCopy) {
            QRectF rect(r.x * sx, r.y * sy, r.w * sx, r.h * sy);
            painter.drawRect(rect);
            // Draw score label above the box
            painter.setPen(QPen(QColor(0, 255, 100), 1));
            painter.drawText(rect.adjusted(2, -14, 2, -14),
                             QString::number(r.score, 'f', 2));
            painter.setPen(QPen(QColor(0, 255, 100), 2));
        }
        painter.end();
    }

    camPreview_->setPixmap(pm);

    // Info line: resolution · fps · detection count · inference ms
    QString infoLine = QString("%1 · %2 fps").arg(cam_->info).arg(cam_->fps);
    if (cam_->boxCount > 0 || cam_->inferenceMs > 0.f) {
        infoLine += QString(" · 目标:%1 · 推理:%2ms")
                        .arg(cam_->boxCount)
                        .arg(cam_->inferenceMs, 0, 'f', 1);
    }
    camInfo_->setText(infoLine);
}

void MainWindow::onProfileChanged() {
    if (!profile_ || !srlProfileView_) return;
    srlProfileView_->setProfile(profile_->version, profile_->seq, profile_->width,
                                profile_->xPitch, profile_->csvFile,
                                profile_->heightdata);
    if (srlProfileInfo_) {
        srlProfileInfo_->setText(
            QString("已提交 v%1 · seq%2 · %3 列 · 间距 %4 mm/点 · %5")
                .arg(profile_->version)
                .arg(profile_->seq)
                .arg(profile_->width)
                .arg(profile_->xPitch, 0, 'f', 4)
                .arg(profile_->csvFile.isEmpty() ? QString("（CSV 未落盘）")
                                                 : profile_->csvFile));
    }
}

void MainWindow::onLogAppended(const QString& line) {
    if (line.isEmpty()) {
        // 初始种子
        logEdit_->setPlainText(log_->visible());
        return;
    }
    if (log_->filter == "全部" || line.startsWith("[" + log_->filter + "]")) {
        logEdit_->appendPlainText(line);
        // Also show in status card event monitor
        if (eventMonitor_) eventMonitor_->append(line);
    }
}

void MainWindow::onLogFilterChanged() {
    logEdit_->setPlainText(log_->visible());
}

/* ================= 录制模式（演示脚本 + 逐帧截图，不跑工艺） ================= */

void MainWindow::enableRecordDemo(const QString& outDir) {
    recDir_ = outDir;
    QDir().mkpath(recDir_);
    demoClock_.start();

    recTimer_ = new QTimer(this);
    recTimer_->setInterval(100);          // 10 fps
    connect(recTimer_, &QTimer::timeout, this, &MainWindow::recordFrame);
    recTimer_->start();

    demoTimer_ = new QTimer(this);
    demoTimer_->setInterval(50);          // 50ms 节拍，按真实时钟对齐动作
    connect(demoTimer_, &QTimer::timeout, this, &MainWindow::demoStep);
    demoTimer_->start();
}

void MainWindow::recordFrame() {
    const QPixmap pm = grab();
    pm.save(QString("%1/frame_%2.png").arg(recDir_)
                .arg(frameIdx_++, 4, 10, QLatin1Char('0')));
}

void MainWindow::demoStep() {
    const int t = int(demoClock_.elapsed());   // 真实时钟（ms）
    auto at = [&](int ms, const std::function<void()>& fn) {
        if (!demoDone_.contains(ms) && t >= ms) {
            demoDone_.insert(ms);
            fn();
        }
    };

    // ---- 演示脚本：导航/刀库/角色/日志（工艺进度不跑） ----
    at(1000, [this] { app_->setLastEvent("演示开始 · 事件总线广播驱动"); });
    at(2000, [this] { navList_->setCurrentRow(2); });      // → 工艺编排
    at(4000, [this] { stepList_->setCurrentRow(3); });     // 选中"切割"
    at(6000, [this] { navList_->setCurrentRow(3); });      // → 刀库
    at(7500, [this] { ctrl_->handleCmd("tool_sel", "3"); });
    at(9500, [this] { ctrl_->handleCmd("tool_sel", "6"); });   // 空位
    at(11000, [this] { ctrl_->handleCmd("tool_in"); });        // 6 号入库
    at(12500, [this] { ctrl_->handleCmd("tool_sel", "4"); });  // 需更换刀
    at(14000, [this] { navList_->setCurrentRow(6); });      // → 日志
    at(16500, [this] { navList_->setCurrentRow(0); });      // → 运行控制
    at(18500, [this] { ctrl_->handleCmd("role", "操作员"); });
    at(20500, [this] { navList_->setCurrentRow(3); });      // 操作员 → 刀库
    at(22500, [this] { navList_->setCurrentRow(0); });
    at(24500, [this] { ctrl_->handleCmd("role", "工程师"); });
    at(28000, [this] { app_->setLastEvent("演示结束 · 帧序列已保存，ffmpeg 合成中"); });
    at(30000, [this] { qApp->quit(); });
}


// Production record page
QWidget* MainWindow::buildProduction() {
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(12);

    // Title
    auto* title = new QLabel("生产记录 (MES)");
    title->setStyleSheet("font-size:18px; font-weight:600; color:#1A1B1C;");
    layout->addWidget(title);

    // Auto add demo records if empty (for demo purpose)
    {
        auto& mgr = wolif::production::ProductionRecordManager::instance();
        if (mgr.GetAllRecords().empty()) {
            // Demo 1: successful full process
            // wolif::production::ProductionRecord rec1;
            // rec1.input_time = "2026-10-14 10:15:23";
            // rec1.finish_time = "2026-10-14 10:16:08";
            // rec1.part_no = "WORKPIECE-20261014-001";
            // rec1.process_name = "完整工艺流程";
            // rec1.operator_name = "雷少斌";
            // rec1.success = true;
            // rec1.remark = "完整9步工艺执行成功，精度0.01mm";
            // rec1.process_sequence = nlohmann::ordered_json::array({"精定位", "粗定位", "旋转", "打磨", "切割", "换刀", "刀检", "翻面", "完工"});
            // rec1.total_duration_sec = 45;
            // mgr.AddRecord(rec1);

            // // Demo 2: successful grind only
            // wolif::production::ProductionRecord rec2;
            // rec2.input_time = "2026-10-14 10:05:11";
            // rec2.finish_time = "2026-10-14 10:05:38";
            // rec2.part_no = "WORKPIECE-20261014-002";
            // rec2.process_name = "打磨 (grind)";
            // rec2.operator_name = "操作员";
            // rec2.success = true;
            // rec2.remark = "打磨工序完成，表面粗糙度达标";
            // rec2.process_sequence = nlohmann::ordered_json::array({"打磨"});
            // rec2.total_duration_sec = 27;
            // mgr.AddRecord(rec2);

            // // Demo 3: failed cut
            // wolif::production::ProductionRecord rec3;
            // rec3.input_time = "2026-10-14 09:58:42";
            // rec3.finish_time = "2026-10-14 09:59:15";
            // rec3.part_no = "WORKPIECE-20261014-003";
            // rec3.process_name = "切割 (cut)";
            // rec3.operator_name = "操作员";
            // rec3.success = false;
            // rec3.remark = "切割尺寸超差，已返工";
            // rec3.process_sequence = nlohmann::ordered_json::array({"切割"});
            // rec3.total_duration_sec = 33;
            // mgr.AddRecord(rec3);
        }
    }

    // Config snapshot section (current process parameters)
    auto* configGroup = new QGroupBox("当前配置快照 (设备+工艺参数)");
    auto* configLayout = new QGridLayout(configGroup);

    // Left: device config (populated by onConfigSnapshot)
    configLayout->addWidget(new QLabel(QString::fromUtf8("【设备连接】")), 0, 0);
    for (int i = 0; i < 4; ++i) {
        snapDevLabels_[i] = new QLabel(QString::fromUtf8("读取中..."));
        configLayout->addWidget(snapDevLabels_[i], i+1, 0);
    }

    // Middle: vision / localization params
    configLayout->addWidget(new QLabel(QString::fromUtf8("【视觉定位参数】")), 0, 1);
    for (int i = 0; i < 4; ++i) {
        snapVisLabels_[i] = new QLabel(QString::fromUtf8("读取中..."));
        configLayout->addWidget(snapVisLabels_[i], i+1, 1);
    }

    // Right: process params
    configLayout->addWidget(new QLabel(QString::fromUtf8("【工艺参数】")), 0, 2);
    for (int i = 0; i < 4; ++i) {
        snapProcLabels_[i] = new QLabel(QString::fromUtf8("读取中..."));
        configLayout->addWidget(snapProcLabels_[i], i+1, 2);
    }

    configGroup->setMaximumHeight(160);
    layout->addWidget(configGroup);

    // Version history section
    auto* versionGroup = new QGroupBox("版本历史 (工艺执行快照)");
    auto* versionLayout = new QVBoxLayout(versionGroup);
    auto* versionTable = new QTableWidget;
    versionTable->setColumnCount(6);
    versionTable->setHorizontalHeaderLabels({"版本号", "时间", "工艺", "结果", "配置快照", "描述"});
    versionTable->horizontalHeader()->setStretchLastSection(true);
    versionTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    versionTable->setMaximumHeight(180);
    versionLayout->addWidget(versionTable);
    layout->addWidget(versionGroup);

    // Top: Record table
    auto* table = new QTableWidget;
    table->setColumnCount(7);
    table->setHorizontalHeaderLabels({"时间", "件号", "工艺", "操作员", "结果", "时长(s)", "备注"});
    table->horizontalHeader()->setStretchLastSection(true);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    layout->addWidget(table, 1);

    // Bottom: Input form
    auto* formGroup = new QGroupBox("新增记录");
    auto* formLayout = new QGridLayout(formGroup);

    auto* partNoLabel = new QLabel("件号:");
    auto* partNoEdit = new QLineEdit;
    partNoEdit->setPlaceholderText("输入工件编号");

    auto* opLabel = new QLabel("操作员:");
    auto* opEdit = new QLineEdit;
    opEdit->setPlaceholderText("输入操作员姓名");

    auto* procLabel = new QLabel("工艺:");
    auto* procCombo = new QComboBox;
    procCombo->addItems({"precision_localization", "coarse_localization", "rotate", "grind", "cut", "tool_change", "tool_inspection"});

    auto* resultLabel = new QLabel("结果:");
    auto* resultCombo = new QComboBox;
    resultCombo->addItems({"OK", "FAIL"});

    auto* remarkLabel = new QLabel("备注:");
    auto* remarkEdit = new QLineEdit;
    remarkEdit->setPlaceholderText("备注信息");

    formLayout->addWidget(partNoLabel, 0, 0);
    formLayout->addWidget(partNoEdit, 0, 1);
    formLayout->addWidget(opLabel, 0, 2);
    formLayout->addWidget(opEdit, 0, 3);
    formLayout->addWidget(procLabel, 0, 4);
    formLayout->addWidget(procCombo, 0, 5);

    formLayout->addWidget(resultLabel, 1, 0);
    formLayout->addWidget(resultCombo, 1, 1);
    formLayout->addWidget(remarkLabel, 1, 2);
    formLayout->addWidget(remarkEdit, 1, 3, 1, 3);

    layout->addWidget(formGroup);

    // Buttons row
    auto* btnRow = new QHBoxLayout;
    auto* addBtn = new QPushButton("新增记录");
    auto* deleteBtn = new QPushButton("删除选中");
    auto* exportCsvBtn = new QPushButton("导出 CSV (Excel)");
    auto* exportJsonBtn = new QPushButton("导出完整报告 (JSON)");
    auto* refreshBtn = new QPushButton("刷新");
    btnRow->addWidget(addBtn);
    btnRow->addWidget(deleteBtn);
    btnRow->addWidget(exportCsvBtn);
    btnRow->addWidget(exportJsonBtn);
    btnRow->addWidget(refreshBtn);
    btnRow->addStretch();
    layout->addLayout(btnRow);

    // Refresh table function (also refresh version history)
    auto refreshTable = [table, versionTable]() {
        auto& mgr = wolif::production::ProductionRecordManager::instance();
        auto records = mgr.GetAllRecords();
        table->setRowCount(records.size());
        versionTable->setRowCount(records.size());
        for (int i = 0; i < records.size(); i++) {
            const auto& r = records[i];
            // Main record table
            table->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(r.input_time)));
            table->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(r.part_no)));
            table->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(r.process_name)));
            table->setItem(i, 3, new QTableWidgetItem(QString::fromStdString(r.operator_name)));
            table->setItem(i, 4, new QTableWidgetItem(r.success ? "OK" : "FAIL"));
            table->setItem(i, 5, new QTableWidgetItem(QString::number(r.total_duration_sec)));
            table->setItem(i, 6, new QTableWidgetItem(QString::fromStdString(r.remark)));
            // Version history table
            QString ver = QString("v%1").arg(i + 1);
            versionTable->setItem(i, 0, new QTableWidgetItem(ver));
            versionTable->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(r.input_time)));
            versionTable->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(r.process_name)));
            versionTable->setItem(i, 3, new QTableWidgetItem(r.success ? "OK" : "FAIL"));
            versionTable->setItem(i, 4, new QTableWidgetItem("config.json + data.json"));
            versionTable->setItem(i, 5, new QTableWidgetItem(QString("工艺执行完成 - %1").arg(r.success ? "成功" : "失败")));
        }
    };

    // Initial refresh
    refreshTable();

    // Wire event-driven auto refresh: ProductionRecordManager fires this callback
    // on the EventBus worker thread when a process.all.finished event arrives.
    // Marshal the refresh onto the Qt GUI thread before touching QTableWidget.
    g_refreshProductionTable = [refreshTable]() {
        QMetaObject::invokeMethod(qApp, [refreshTable]() {
            refreshTable();
        }, Qt::QueuedConnection);
    };
    // Also register via the manager's official setter (single dispatch chain).
    wolif::production::ProductionRecordManager::instance().SetOnRecordAdded(
        []() {
            if (g_refreshProductionTable) g_refreshProductionTable();
        });

    // Qt Model/View: when production record manager gets new event,
    // it will directly update the table model, Qt view auto refreshes

    // Add button click
    QObject::connect(addBtn, &QPushButton::clicked, [=]() {
        wolif::production::ProductionRecord rec;
        rec.input_time = wolif::production::ProductionRecordManager::NowString();
        rec.finish_time = rec.input_time;
        rec.part_no = partNoEdit->text().toStdString();
        rec.process_name = procCombo->currentText().toStdString();
        rec.operator_name = opEdit->text().toStdString();
        rec.success = (resultCombo->currentText() == "OK");
        rec.remark = remarkEdit->text().toStdString();
        rec.process_sequence = nlohmann::ordered_json::array({rec.process_name});
        rec.total_duration_sec = 0;

        auto& mgr = wolif::production::ProductionRecordManager::instance();
        mgr.AddRecord(rec);

        // Clear form
        partNoEdit->clear();
        opEdit->clear();
        remarkEdit->clear();

        refreshTable();
    });

    // Export CSV button click
    QObject::connect(exportCsvBtn, &QPushButton::clicked, [=]() {
        auto& mgr = wolif::production::ProductionRecordManager::instance();
        mgr.ExportToCSV();
        // Get absolute path
        char* cwd = getcwd(NULL, 0);
        std::string path = std::string(cwd) + "/production_records.csv";
        free(cwd);
        QMessageBox::information(this, "导出成功", 
            QString("CSV 文件位置:\n%1\n\n用 Excel 打开即可查看").arg(QString::fromStdString(path)));
    });

    // Export full JSON report button click
    QObject::connect(exportJsonBtn, &QPushButton::clicked, [=]() {
        auto& mgr = wolif::production::ProductionRecordManager::instance();
        mgr.SaveToFile("./production_report_full.json");
        char* cwd = getcwd(NULL, 0);
        std::string path = std::string(cwd) + "/production_report_full.json";
        free(cwd);
        QMessageBox::information(this, "导出成功", 
            QString("完整报告位置:\n%1\n\n包含所有版本快照、配置参数、生产记录").arg(QString::fromStdString(path)));
    });

    // Delete button click
    QObject::connect(deleteBtn, &QPushButton::clicked, [=]() {
        int row = table->currentRow();
        if (row < 0) {
            QMessageBox::warning(this, "提示", "请先选中要删除的记录");
            return;
        }
        auto& mgr = wolif::production::ProductionRecordManager::instance();
        mgr.DeleteRecord(row);
        refreshTable();
    });

    // Refresh button click
    QObject::connect(refreshBtn, &QPushButton::clicked, refreshTable);

    return page;
}
