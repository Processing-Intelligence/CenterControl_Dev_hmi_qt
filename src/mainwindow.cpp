/*
 * Copyright (c) 2026 Wolif
 * All rights reserved.
 */
#include "mainwindow.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDebug>
#include <QDir>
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

#include <functional>

#include "mvc/controller.h"
#include "mvc/models.h"
#include "trajectory_widget.h"

namespace {
const char* kNavItems[] = {"运行控制", "设备监控", "工艺编排", "刀库管理",
                           "参数配置", "轨迹管理", "日志中心"};
// 工程师专属页索引
const int kEngPages[] = {2, 4, 5, 6};
}

MainWindow::MainWindow(wolif::hmi::AppModel* app, wolif::hmi::RecipeModel* recipe,
                       wolif::hmi::ToolRackModel* rack, wolif::hmi::DeviceModel* dev,
                       wolif::hmi::TrajectoryModel* traj, wolif::hmi::LogModel* log,
                       wolif::hmi::Controller* ctrl, QWidget* parent)
    : QMainWindow(parent), app_(app), recipe_(recipe), rack_(rack),
      dev_(dev), traj_(traj), log_(log), ctrl_(ctrl) {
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
    stacked_->addWidget(buildP2());  // 1
    stacked_->addWidget(buildP3());  // 2
    stacked_->addWidget(buildP4());  // 3
    stacked_->addWidget(buildP5());  // 4
    stacked_->addWidget(buildP6());  // 5
    stacked_->addWidget(buildP7());  // 6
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
        "完整工艺流程（7 步）",
        "打磨-单步",
        "切割-单步",
        "精定位-单步",
        "换刀-单步"
    });
    auto* paramIn = new QLineEdit("260");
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
    rebuildFlowChart(QString("完整工艺流程（7 步）"));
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
    auto* pwmIn = new QLineEdit("50");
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
    auto* rl = new QVBoxLayout(rightCard);
    auto* t2 = new QLabel("步骤编辑表单");
    t2->setProperty("class", "card-title");
    rl->addWidget(t2);
    auto* form = new QFormLayout;
    stepName_ = new QLineEdit;
    stepData_ = new QLineEdit;
    auto* unitSel = new QComboBox;
    unitSel->addItems({"grind · 打磨", "cut · 切割", "rotate · 旋转",
                       "coarse_localization · 粗定位", "precision_localization · 精定位",
                       "tool_change · 换刀"});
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
    const QStringList groups = {"网络连接", "粗定位", "精定位", "容量 · 安全 · 终止"};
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
    auto mkGroup = [](const QStringList& fields, const QStringList& values) {
        auto* w = new QWidget;
        auto* vl = new QVBoxLayout(w);
        auto* form = new QFormLayout;
        for (int i = 0; i < fields.size(); ++i) {
            auto* e = new QLineEdit(values.value(i));
            e->setProperty("class", "input");
            form->addRow(fields[i], e);
        }
        vl->addLayout(form);
        vl->addStretch();
        return w;
    };
    paramStack_->addWidget(mkGroup({"相机 IP", "PLC IP", "PLC Rack / Slot", "非夕 IP", "线扫 IP"},
                                   {"192.168.2.30", "192.168.1.10", "0 / 1", "192.168.1.20", "192.168.2.30"}));
    paramStack_->addWidget(mkGroup({"精度", "搜索次数", "MapCoeff A", "MapCoeff B"},
                                   {"0.5", "3", "1.000", "0.000"}));
    paramStack_->addWidget(mkGroup({"精度", "MapCoeff C1..C6"},
                                   {"0.1", "1.000 / 0.000 / 0.000 / 1.000 / 0.000 / 0.000"}));
    paramStack_->addWidget(mkGroup({"Grind 容量", "Cut 容量", "位置终止条件", "力终止条件"},
                                   {"100", "100", "0.5 mm", "10 N"}));
    fl->addWidget(paramStack_);

    auto* btnRow = new QHBoxLayout;
    btnRow->addStretch();
    auto* resetBtn = new QPushButton("恢复默认");
    auto* checkBtn = new QPushButton("校验");
    auto* saveBtn = new QPushButton("保存");
    resetBtn->setProperty("class", "btn");
    checkBtn->setProperty("class", "btn warn");
    saveBtn->setProperty("class", "btn primary");
    connect(resetBtn, &QPushButton::clicked, this, [this] {
        app_->setLastEvent("已恢复默认值");
    });
    connect(checkBtn, &QPushButton::clicked, this, [this] {
        app_->setLastEvent("校验通过：所有字段类型/范围合法");
    });
    connect(saveBtn, &QPushButton::clicked, this, [this] {
        app_->setLastEvent("配置已保存 → 总线 device.config 发布");
    });
    btnRow->addWidget(resetBtn);
    btnRow->addWidget(checkBtn);
    btnRow->addWidget(saveBtn);
    fl->addLayout(btnRow);
    l->addWidget(formCard, 1);
    return page;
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
    const char* unitNames[] = {"精定位", "粗定位", "旋转", "打磨", "切割", "换刀", "刀检"};

    if (recipe.contains("打磨")) {
        showIndices = {3};  // only grind
    } else if (recipe.contains("切割")) {
        showIndices = {4};  // only cut
    } else if (recipe.contains("精定位")) {
        showIndices = {0};  // only precision
    } else if (recipe.contains("换刀")) {
        showIndices = {5};  // only tool_change
    } else {
        showIndices = {0, 1, 2, 3, 4, 5, 6};  // full process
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
