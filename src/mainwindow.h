/*
 * Copyright (c) 2026 Wolif
 * All rights reserved.
 */

// ============================================================
// mainwindow.h —— MVC 的 View 层（主窗口）
//
// 职责：只做控件构建 + 按 Model 信号重绘。
//   - 不持有任何业务数据（数据全在 Model）
//   - 交互（按钮点击）一律转发 Controller::handleCmd → 广播
//   - Model 信号 → 槽刷新对应控件
// ============================================================

#ifndef WOLIF_HMI_MAINWINDOW_H
#define WOLIF_HMI_MAINWINDOW_H

#include <QElapsedTimer>
#include <QMainWindow>
#include <QMap>
#include <QSet>
#include <QWidget>

#include "Event/event_bus.h"   // SubscriptionHandle：线扫/非夕响应事件订阅

class QLabel;
class QLineEdit;
class QListWidget;
class QStackedWidget;
class QProgressBar;
class QPushButton;
class QComboBox;
class QLineEdit;
class QPlainTextEdit;
class QTextEdit;
class QHBoxLayout;
class TrajectoryWidget;

namespace wolif {
namespace hmi {
class AppModel;
class RecipeModel;
class ToolRackModel;
class DeviceModel;
class TrajectoryModel;
class LogModel;
class CameraModel;
class ProfileModel;
class ProfileWidget;
class Controller;
}  // namespace hmi
}  // namespace wolif

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow(wolif::hmi::AppModel* app, wolif::hmi::RecipeModel* recipe,
               wolif::hmi::ToolRackModel* rack, wolif::hmi::DeviceModel* dev,
               wolif::hmi::TrajectoryModel* traj, wolif::hmi::LogModel* log,
               wolif::hmi::CameraModel* cam, wolif::hmi::ProfileModel* profile,
               wolif::hmi::Controller* ctrl, QWidget* parent = nullptr);
    ~MainWindow() override;

    /// 录制模式：演示脚本 + 逐帧 grab 存 PNG（10fps），不跑工艺
    void enableRecordDemo(const QString& outDir);

private:
    /// @brief Rebuild the flow chart based on selected recipe.
    void rebuildFlowChart(const QString& recipe);

private slots:
    void recordFrame();
    void demoStep();
private slots:
    // Model 信号 → View 重绘
    void onRoleChanged();
    void onRunStateChanged();
    void onStepChanged();
    void onEventChanged();
    void onRecipeListChanged();
    void onRecipeSelChanged(int index);
    void onToolSelChanged(int index);
    void onToolChanged();
    void onDevChanged(int idx);
    void onMotorChanged();
    void onTrajChanged(int index);
    void onLogAppended(const QString& line);
    void onLogFilterChanged();
    void onConfigSnapshot(const QString& json);
    /// @brief CameraModel::frameChanged -> repaint the live preview.
    void onCameraFrameChanged();
    /// @brief ProfileModel::profileChanged -> repaint the waveform.
    void onProfileChanged();
    /// @brief srlink.resp：线扫测试页结果回显（GUI 线程）。
    void onSrlResponse(const QString& action, bool ok, int rc, const QString& message);
    /// @brief flexiv.resp：非夕测试页结果回显（GUI 线程）。
    void onFlexivResponse(const QString& action, bool ok, int rc, const QString& message);

signals:
    /// @brief 事件总线响应 → GUI 线程（订阅回调跑在 dispatcher 线程，只 emit 信号）。
    void srlResponseReceived(const QString& action, bool ok, int rc, const QString& message);
    void flexivResponseReceived(const QString& action, bool ok, int rc, const QString& message);

private:
    // 框架构建（纯控件，无数据）
    QWidget* buildTitleBar();
    QWidget* buildStatusBar();
    QWidget* buildNav();
    QWidget* buildP1();
    QWidget* buildP2();
    QWidget* buildP3();
    QWidget* buildP4();
    QWidget* buildP5();
    QWidget* buildP6();
    QWidget* buildP7();
    QWidget* buildProduction();  // Production record page
    QWidget* buildCameraPage();  // Camera test page
    QWidget* buildSrlTestPage(); // SRLink line-scan test page
    QWidget* buildFlexivTestPage(); // 非夕设备测试（Modbus：开/关连接·走点位·读点位）

    // 渲染辅助
    void renderToolCells();
    void renderDetail();

    // 控件引用
    QLabel* runBadge_ = nullptr;
    QTextEdit* eventMonitor_ = nullptr;
    QWidget* flowWidget_ = nullptr;
    QHBoxLayout* flowLayout_ = nullptr;
    QLabel* unitLabels_[7] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    QLabel* gRecipe_ = nullptr;
    QLabel* gStep_ = nullptr;
    QLabel* gFlexiv_ = nullptr;
    QLabel* gRole_ = nullptr;
    QLabel* lastEventLabel_ = nullptr;
    QPushButton* roleOpBtn_ = nullptr;
    QPushButton* roleEngBtn_ = nullptr;
    QListWidget* navList_ = nullptr;
    QStackedWidget* stacked_ = nullptr;

    QPushButton* btnStart_ = nullptr;
    QPushButton* btnPause_ = nullptr;
    QPushButton* btnResume_ = nullptr;
    QPushButton* btnStop_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QLabel* curUnit_ = nullptr;
    QLabel* curStepIdx_ = nullptr;
    QLabel* curState_ = nullptr;
    QLabel* scState_ = nullptr;
    QLabel* scUnit_ = nullptr;
    QLabel* scStep_ = nullptr;

    QLabel* devState_[4] = {nullptr, nullptr, nullptr, nullptr};
    QLabel* meterVal_[6] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};

    QListWidget* stepList_ = nullptr;
    QLineEdit* stepName_ = nullptr;
    QLineEdit* stepData_ = nullptr;
    QList<QPushButton*> toolCells_;
    QLabel* toolDetail_ = nullptr;
    QListWidget* trajList_ = nullptr;
    TrajectoryWidget* trajView_ = nullptr;
    QLabel* trajHint_ = nullptr;
    QPlainTextEdit* logEdit_ = nullptr;
    QList<QPushButton*> filterBtns_;
    QStackedWidget* paramStack_ = nullptr;
    QList<QPushButton*> paramNavBtns_;
    QMap<QString, QLineEdit*> paramEdits_;   // key -> edit field
    QList<QString> paramOrder_;              // display order of keys
    // P7 config snapshot labels (refreshed by onConfigSnapshot)
    QLabel* snapDevLabels_[4] = {nullptr,nullptr,nullptr,nullptr};
    QLabel* snapVisLabels_[4] = {nullptr,nullptr,nullptr,nullptr};
    QLabel* snapProcLabels_[4] = {nullptr,nullptr,nullptr,nullptr};

    // 相机实时预览（P1 相机测试卡片）
    QLabel* camPreview_ = nullptr;
    QLabel* camInfo_ = nullptr;

    // 线扫轮廓波形（线扫测试页）
    wolif::hmi::ProfileWidget* srlProfileView_ = nullptr;
    QLabel* srlProfileInfo_ = nullptr;

    // 线扫测试 / 非夕测试：结果回显（事件总线响应写入）
    QTextEdit* srlResult_ = nullptr;
    QTextEdit* flexivResult_ = nullptr;
    QLabel* flexivConnState_ = nullptr;                   ///< 非夕连接状态栏（QTimer 轮询 flexiv.check.connection 更新）
    wolif::event::SubscriptionHandle sub_srl_resp_;     ///< srlink.resp 订阅句柄
    wolif::event::SubscriptionHandle sub_flexiv_resp_;  ///< flexiv.resp 订阅句柄

    // 录制模式
    QTimer* recTimer_ = nullptr;
    QTimer* demoTimer_ = nullptr;
    int frameIdx_ = 0;
    QString recDir_ = "rec";
    QElapsedTimer demoClock_;
    QSet<int> demoDone_;

    // 引用
    wolif::hmi::AppModel* app_ = nullptr;
    wolif::hmi::RecipeModel* recipe_ = nullptr;
    wolif::hmi::ToolRackModel* rack_ = nullptr;
    wolif::hmi::DeviceModel* dev_ = nullptr;
    wolif::hmi::TrajectoryModel* traj_ = nullptr;
    wolif::hmi::LogModel* log_ = nullptr;
    wolif::hmi::CameraModel* cam_ = nullptr;
    wolif::hmi::ProfileModel* profile_ = nullptr;
    wolif::hmi::Controller* ctrl_ = nullptr;
};

#endif  // WOLIF_HMI_MAINWINDOW_H
