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
 *   - Subscribe to process.* state events and drive AppModel progress
 *     (replaces the previous fake tickProgress timer).
 *   - In offline mode, simulate PLC motor telemetry via heartbeat().
 */

#ifndef __WOLIF_HMI_CONTROLLER_H__
#define __WOLIF_HMI_CONTROLLER_H__

#include <QObject>
#include <QTimer>
#include <QString>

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

/**
 * @brief Qt MVC Controller.
 *
 * Subscriptions are stored as member SubscriptionHandle so they stay alive
 * for the Controller's lifetime; the previous code dropped the returned
 * handle and the subscription was disconnected immediately.
 */
class Controller : public QObject {
    Q_OBJECT
public:
    class Scheduler;
    Controller(AppModel* app, RecipeModel* recipe, ToolRackModel* rack,
               DeviceModel* dev, TrajectoryModel* traj, LogModel* log,
               scheduler::Scheduler* scheduler = nullptr,
               QObject* parent = nullptr);

    /// @brief Called by the View to dispatch a user command.
    void handleCmd(const QString& cmd, const QString& data = {});

    /// @brief Set the currently selected recipe (creates via ProcessFlowFactory).
    void setCurrentFlow(const QString& recipe);

    /// @brief Start heartbeat and log timers (offline telemetry).
    void startSim();
    /// @brief Stop all timers.
    void stopSim();

signals:
    /// Emitted when a process unit state changes (thread-safe, auto-posted to main thread).
    void processStateUpdated(const QString& unit, int state, int data);
    /// Emitted when a process node state changes.
    void processNodeUpdated(const QString& unit, int nodeIdx, int state, int errCode);
    /// Emitted when device online/offline event occurs.
    void deviceStateUpdated(const QString& device, const QString& state);

private slots:
    void heartbeat();   ///< Simulate PLC motor telemetry (voltage/current/rpm/temp).
    void pushLog();     ///< Emit a synthetic log line.
    void tick();        ///< Poll EventBus and refresh Model.

private:
    void processCmd(const QString& cmd, const QString& data);

    AppModel* app_;
    RecipeModel* recipe_;
    ToolRackModel* rack_;
    DeviceModel* dev_;
    TrajectoryModel* traj_;
    LogModel* log_;
    std::shared_ptr<wolif::process::ProcessFlowBase> currentFlow_;

    QTimer* heartbeatTimer_ = nullptr;
    QTimer* logTimer_ = nullptr;
    QTimer* tickTimer_ = nullptr;  ///< Poll EventBus and refresh Model
    int beat_ = 0;
    scheduler::Scheduler* scheduler_ = nullptr;

    // RAII subscriptions kept alive for the Controller's lifetime.
    wolif::event::SubscriptionHandle sub_ui_cmd_;
    wolif::event::SubscriptionHandle sub_dev_online_;
    wolif::event::SubscriptionHandle sub_dev_offline_;
    wolif::event::SubscriptionHandle sub_process_;
    wolif::event::SubscriptionHandle sub_process_node_;
};

}  // namespace hmi
}  // namespace wolif

#endif  // __WOLIF_HMI_CONTROLLER_H__
