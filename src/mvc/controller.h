/*
 * Copyright (c) 2026 Wolif
 * All rights reserved.
 */

/**
 * @file
 * @brief MVC Controller bridging the Qt View and the backend event bus.
 *
 * Responsibilities:
 *   - Forward View interactions as ui.cmd events on the bus.
 *   - Subscribe to device.online / device.offline and update DeviceModel.
 *   - Subscribe to process.* state events and drive AppModel progress.
 *   - Subscribe to sys.log and mirror them into LogModel.
 *   - Subscribe to motor.telemetry and forward to DeviceModel on GUI thread.
 *
 * Threading contract:
 *   All EventBus subscriptions run on the EventBus dispatcher thread (once
 *   EventBus::start() has been called). Subscribers MUST NOT touch QObject
 *   state directly. They only emit Qt signals; Qt auto-posts them to the
 *   thread where the Controller lives (the GUI thread), where the slots
 *   below safely mutate Models.
 */

#ifndef __WOLIF_HMI_CONTROLLER_H__
#define __WOLIF_HMI_CONTROLLER_H__

#include <QObject>
#include <QTimer>
#include <QString>

#include <chrono>
#include <cstdint>
#include <memory>
#include <vector>

#include "Event/events.h"
#include "Event/event_bus.h"
#include "Process/process_flow.h"
#include "Process/process_flow_factory.h"

namespace wolif {
namespace scheduler { class Scheduler; }
namespace hmi {

class AppModel;
class RecipeModel;
class ToolRackModel;
class DeviceModel;
class TrajectoryModel;
class LogModel;
class CameraModel;
class ProfileModel;
struct Box;   ///< forward-declared (defined in models.h)

/**
 * @brief Qt MVC Controller.
 *
 * All bus subscriptions are stored as member SubscriptionHandle so they stay
 * alive for the Controller's lifetime and are disconnected on destruction.
 */
class Controller : public QObject {
    Q_OBJECT
public:
    Controller(AppModel* app, RecipeModel* recipe, ToolRackModel* rack,
               DeviceModel* dev, TrajectoryModel* traj, LogModel* log,
               CameraModel* cam, ProfileModel* profile,
               scheduler::Scheduler* scheduler = nullptr,
               QObject* parent = nullptr);
    ~Controller() override;

    /// @brief Called by the View to dispatch a user command.
    /// Publishes a UiCmdEvent on the bus; the matching slot runs on GUI thread.
    void handleCmd(const QString& cmd, const QString& data = {});

    /// @brief Set the currently selected recipe (creates via ProcessFlowFactory).
    void setCurrentFlow(const QString& recipe);

    /// @brief Start offline telemetry / log timers (only when no real driver
    ///        is publishing; safe to call in stub/offline mode).
    void startSim();
    /// @brief Stop all timers.
    void stopSim();

signals:
    // Internal: forwarded from bus (dispatcher thread) to GUI-thread slots.
    void processStateRequested(const QString& unit, int state, int data);
    void processNodeRequested(const QString& unit, int nodeIdx, int state, int errCode);
    void deviceOnlineRequested(const QString& device, const QString& ip);
    void deviceOfflineRequested(const QString& device, const QString& reason);
    void estopRequested(bool active);
    void sysLogRequested(const QString& level, const QString& source, const QString& message);
    void telemetryRequested(double voltage, double current, double rpm, double temp);
    void uiCmdRequested(const QString& cmd, const QString& data);
    void toolChangeRequested(int toolPos, bool success);
    void recipeLoadedRequested(const QString& name, int version);
    void configSnapshotRequested(const QString& json);
    void configSavedRequested(bool ok, const QString& message);
    /// @brief Forwarded to MainWindow for form population.
    void configSnapshotForwarded(const QString& json);
    /// @brief Camera frame arrived on the bus (dispatcher thread).
    void cameraFrameRequested(uint64_t seq, uint32_t width, uint32_t height,
                              uint32_t pixelType, uint32_t stride,
                              std::shared_ptr<const std::vector<uint8_t>> data);
    /// @brief Detection result arrived on the bus (dispatcher thread).
    void detectionRequested(const QVector<wolif::hmi::Box>& boxes,
                            uint64_t frameSeq, float inferMs);
    /// @brief Committed line-scan profile arrived on the bus (dispatcher thread).
    void profileCommittedRequested(uint64_t version, uint64_t seq,
                                   uint32_t width, double xPitch,
                                   const QString& csvFile,
                                   const QVector<int>& heights);
    /// @brief Material-layer persistence failed (data is fine, CSV not written).
    void profilePersistFailedRequested(const QString& csvFile, int errorCode);

private slots:
    // GUI-thread handlers (connected with AutoConnection -> Queued when needed).
    void onProcessState(const QString& unit, int state, int data);
    void onProcessNode(const QString& unit, int nodeIdx, int state, int errCode);
    void onDeviceOnline(const QString& device, const QString& ip);
    void onDeviceOffline(const QString& device, const QString& reason);
    void onEstop(bool active);
    void onSysLog(const QString& level, const QString& source, const QString& message);
    void onUiCmd(const QString& cmd, const QString& data);
    void onToolChange(int toolPos, bool success);
    void onRecipeLoaded(const QString& name, int version);
    void onConfigSnapshot(const QString& json);
    void onConfigSaved(bool ok, const QString& message);
    /// @brief GUI-thread handler: converts pixels and writes CameraModel cache.
    void onCameraFrame(uint64_t seq, uint32_t width, uint32_t height,
                       uint32_t pixelType, uint32_t stride,
                       std::shared_ptr<const std::vector<uint8_t>> data);
    /// @brief GUI-thread handler: writes detection boxes into CameraModel.
    void onDetection(const QVector<wolif::hmi::Box>& boxes,
                     uint64_t frameSeq, float inferMs);
    /// @brief GUI-thread handler: writes committed profile into ProfileModel.
    void onProfileCommitted(uint64_t version, uint64_t seq,
                            uint32_t width, double xPitch,
                            const QString& csvFile, const QVector<int>& heights);
    /// @brief GUI-thread handler: log "data collected but CSV persist failed".
    void onProfilePersistFailed(const QString& csvFile, int errorCode);

    // Offline shim timers.
    void heartbeat();
    void pushLog();

private:
    void processCmd(const QString& cmd, const QString& data);

    AppModel* app_;
    RecipeModel* recipe_;
    ToolRackModel* rack_;
    DeviceModel* dev_;
    TrajectoryModel* traj_;
    LogModel* log_;
    CameraModel* cam_;
    ProfileModel* profile_;
    std::shared_ptr<wolif::process::ProcessFlowBase> currentFlow_;
    wolif::event::SubscriptionHandle sub_detection_;

    QTimer* heartbeatTimer_ = nullptr;
    QTimer* logTimer_ = nullptr;
    int beat_ = 0;
    scheduler::Scheduler* scheduler_ = nullptr;

    std::chrono::steady_clock::time_point processStart_;
    bool processStarted_ = false;

    // RAII subscriptions kept alive for the Controller's lifetime.
    wolif::event::SubscriptionHandle sub_ui_cmd_;
    wolif::event::SubscriptionHandle sub_dev_online_;
    wolif::event::SubscriptionHandle sub_dev_offline_;
    wolif::event::SubscriptionHandle sub_process_;
    wolif::event::SubscriptionHandle sub_process_node_;
    wolif::event::SubscriptionHandle sub_estop_;
    wolif::event::SubscriptionHandle sub_sys_log_;
    wolif::event::SubscriptionHandle sub_telemetry_;
    wolif::event::SubscriptionHandle sub_tool_change_;
    wolif::event::SubscriptionHandle sub_recipe_;
    wolif::event::SubscriptionHandle sub_config_snap_;
    wolif::event::SubscriptionHandle sub_config_saved_;
    wolif::event::SubscriptionHandle sub_cam_frame_;
    wolif::event::SubscriptionHandle sub_profile_committed_;
    wolif::event::SubscriptionHandle sub_profile_persist_failed_;
};

}  // namespace hmi
}  // namespace wolif

#endif  // __WOLIF_HMI_CONTROLLER_H__
