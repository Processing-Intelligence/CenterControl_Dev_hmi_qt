/*
 * Copyright (c) 2026 Wolif
 * All rights reserved.
 */
#include "controller.h"
#include "Process/process_flow.h"
#include "Process/process_flow_factory.h"
#include <iostream>
#include "Scheduler/scheduler.h"
#include "Scheduler/command.h"

#include <QDebug>
#include <cmath>
#include <random>

#include "Event/event_bus.h"
#include "models.h"

using wolif::event::EventBus;

namespace {

// Offline telemetry jitter generator.
std::mt19937 rng(20261017);
double jitter(double base, double amp) {
    std::uniform_real_distribution<double> d(-amp, amp);
    return base + d(rng);
}

// Synthetic log seed lines (offline mode).
struct LogSeed {
    const char* level;
    const char* source;
    const char* msg;
};
const LogSeed kSeed[] = {
    {"INFO",  "PLC",      "PLC stub connected (Modbus simulated, no real bus)"},
    {"WARN",  "FLEXIV",   "Spindle temperature above 58 C"},
    {"DEBUG", "EVENT",    "Subscribed to ui.cmd / device.* / process.*"},
    {"INFO",  "RECIPE",   "Recipe loaded: part=24, current step=19"},
    {"ERROR", "PLC",      "Modbus read error, retry 1/3"},
    {"INFO",  "TOOL",     "Tool magazine: 24 slots, current=1"},
    {"WARN",  "ROUTER",   "No process.heartbeat published in 800ms"},
    {"INFO",  "FLEXIV",   "RDK connected, joint limits enabled"},
    {"INFO",  "SRLINK",   "Line-scan link ready, profile size=100"},
    {"ERROR", "FLEXIV",   "RDK heartbeat timeout, reconnecting"},
};
constexpr int kSeedN = sizeof(kSeed) / sizeof(kSeed[0]);

// Map a device name to the DeviceModel row index.
int deviceIndex(const std::string& name) {
    if (name == "PLC")     return 0;
    if (name == "flexiv")  return 1;
    if (name == "srlink") return 2;
    return 3;
}

}  // namespace

namespace wolif {
namespace hmi {

Controller::Controller(AppModel* app, RecipeModel* recipe, ToolRackModel* rack,
                       DeviceModel* dev, TrajectoryModel* traj, LogModel* log,
                       scheduler::Scheduler* scheduler,
                       QObject* parent)
    : QObject(parent), app_(app), recipe_(recipe), rack_(rack),
      dev_(dev), traj_(traj), log_(log), scheduler_(scheduler) {

    // Initialize default process flow (full process)
    currentFlow_ = std::make_shared<wolif::process::FullProcessFlow>();

    // ---- ui.cmd: View interactions -> backend command processing ----
    sub_ui_cmd_ = EventBus::instance().subscribe<wolif::event::UiCmdEvent>(
        wolif::event::topic::kUiCmd,
        [this](const wolif::event::UiCmdEvent& e) {
            processCmd(QString::fromStdString(e.cmd),
                       QString::fromStdString(e.data));
        });

    // ---- device.online: stub driver Open() success ----
    sub_dev_online_ = EventBus::instance().subscribe<wolif::event::DeviceOnlineEvent>(
        wolif::event::topic::kDeviceOnline,
        [this](const wolif::event::DeviceOnlineEvent& e) {
            const int idx = deviceIndex(e.device);
            const QString name = QString::fromStdString(e.device);
            dev_->setDevState(idx, name, "ok");
            app_->setLastEvent(QString("%1 online at %2")
                                   .arg(name, QString::fromStdString(e.ip)));
        });

    // ---- device.offline: stub driver Close() or OnDeviceLost ----
    sub_dev_offline_ = EventBus::instance().subscribe<wolif::event::DeviceOfflineEvent>(
        wolif::event::topic::kDeviceOffline,
        [this](const wolif::event::DeviceOfflineEvent& e) {
            const int idx = deviceIndex(e.device);
            const QString name = QString::fromStdString(e.device);
            dev_->setDevState(idx, name, "off");
            app_->setLastEvent(QString("%1 offline: %2")
                                   .arg(name, QString::fromStdString(e.reason)));
        });

    // ---- process.*: real ProcessUnit state transitions ----
    // Subscription runs on EventBus worker thread. We emit a Qt signal instead
    // of touching Model directly - Qt auto-posts the signal to main thread.
    sub_process_ = EventBus::instance().subscribe<wolif::event::ProcessStateEvent>(
        "process.*",
        [this](const wolif::event::ProcessStateEvent& e) {
            emit processStateUpdated(
                QString::fromStdString(e.unit),
                e.state,
                e.data);
        });

    // Also subscribe to node-level events: process.*.node.*.state
    // NodeStateEvent topic format: process.<id>.node.<idx>.state
    // EventBus wildcard only supports single-level, so we can't use multi-level wildcards.
    // Instead, subscribe to "process.*" and hope all process.* events come through,
    // or just subscribe per-unit. For now, let's try a simpler approach:
    // we'll just count nodes in the processStateUpdated callback.
    sub_process_node_ = EventBus::instance().subscribe<wolif::event::NodeStateEvent>(
        "process.*",
        [this](const wolif::event::NodeStateEvent& e) {
            emit processNodeUpdated(
                QString::fromStdString(e.unit),
                e.node_index,
                e.state,
                e.error_code);
        });

    // Connect signal to our own slot (auto-queued to main thread).
    connect(this, &Controller::processStateUpdated,
            this, [this](const QString& unit, int state, int data) {
        QString status;
        switch (state) {
            case 1:  // RUNNING
                app_->setUnit(unit);
                app_->setRunState(AppModel::Running);
                status = QString("▶ Running: %1").arg(unit);
                app_->setLastEvent(status);
                log_->append("INFO", "PROCESS", status);
                break;
            case 2:  // SUCCESS
                app_->setStep(app_->step + 1);
                status = QString("✓ Done: %1 (%2/%3)")
                             .arg(unit)
                             .arg(app_->step)
                             .arg(app_->totalSteps);
                app_->setLastEvent(status);
                log_->append("INFO", "PROCESS", status);
                if (app_->step >= app_->totalSteps) {
                    app_->setRunState(AppModel::Idle);
                    QString allDone = "✓ All units finished.";
                    app_->setLastEvent(allDone);
                    log_->append("INFO", "PROCESS", allDone);
                    // Reset progress for next run
                    app_->setStep(0);
                    app_->setUnit("-");
                }
                break;
            case 3:  // FAILED
                app_->setRunState(AppModel::Idle);
                status = QString("✗ FAILED: %1 (code=%2)").arg(unit).arg(data);
                app_->setLastEvent(status);
                log_->append("ERROR", "PROCESS", status);
                break;
            case 4:  // ABORTED
                app_->setRunState(AppModel::Idle);
                status = QString("✗ Aborted: %1").arg(unit);
                app_->setLastEvent(status);
                log_->append("WARN", "PROCESS", status);
                break;
            default:  // IDLE
                break;
        }
    });

    connect(this, &Controller::processNodeUpdated,
            this, [this](const QString& unit, int nodeIdx, int state, int errCode) {
        QString status;
        switch (state) {
            case 1:  // RUNNING
                status = QString("  └─ Node %1 running...").arg(nodeIdx);
                log_->append("INFO", "NODE", status);
                break;
            case 2:  // SUCCESS
                status = QString("  └─ Node %1 done ✓").arg(nodeIdx);
                log_->append("INFO", "NODE", status);
                break;
            case 3:  // FAILED
                status = QString("  └─ Node %1 FAILED (code=%2) ✗").arg(nodeIdx).arg(errCode);
                log_->append("ERROR", "NODE", status);
                break;
        }
    });

    // ---- timers ----
    heartbeatTimer_ = new QTimer(this);
    heartbeatTimer_->setInterval(2000);  // 2s: less frequent UI updates, no lag
    connect(heartbeatTimer_, &QTimer::timeout, this, &Controller::heartbeat);

    // Tick timer: poll EventBus every 100ms and refresh UI
    // tickTimer_ removed: tick() was empty, just wasting UI thread cycles
    logTimer_ = new QTimer(this);
    logTimer_->setInterval(2500);
    connect(logTimer_, &QTimer::timeout, this, &Controller::pushLog);
}

void Controller::startSim() {
    heartbeatTimer_->start();
    logTimer_->start();
}

void Controller::stopSim() {
    heartbeatTimer_->stop();
    logTimer_->stop();
}

void Controller::setCurrentFlow(const QString& recipe) {
    currentFlow_ = wolif::process::ProcessFlowFactory::create(recipe.toStdString());
    // Reset progress state when recipe changes
    app_->totalSteps = currentFlow_->totalSteps();
    app_->setStep(0);
    app_->setUnit("-");
    app_->setRunState(AppModel::Idle);
    app_->setLastEvent(QString("Recipe: %1").arg(recipe));
}

void Controller::handleCmd(const QString& cmd, const QString& data) {
    std::cout << "[handleCmd] called with: " << cmd.toStdString() << std::endl;
    // Call directly, don't go through EventBus (simpler, no async delay)
    processCmd(cmd, data);
}

void Controller::processCmd(const QString& cmd, const QString& data) {
    if (cmd == "start") {
        std::cout << "[processCmd] start received, scheduler_=" << scheduler_ << std::endl;
        app_->setStep(0);
        app_->setRunState(AppModel::Running);
        app_->setLastEvent("Started, running full process flow...");
        if (scheduler_) {
            auto cmd = std::make_shared<scheduler::RunProcessCommand>();
            cmd->process_list = currentFlow_->unitIds();
            std::cout << "[processCmd] submitting RunProcessCommand with " << cmd->process_list.size() << " units" << std::endl;
            scheduler_->submit(cmd);
        } else {
            std::cout << "[processCmd] ERROR: scheduler_ is null!" << std::endl;
        }
    } else if (cmd == "pause") {
        std::cout << "[processCmd] pause received" << std::endl;
        app_->setRunState(AppModel::Paused);
        app_->setLastEvent(QString("Paused at step %1/%2")
                               .arg(app_->step).arg(app_->totalSteps));
        wolif::event::PauseEvent ev;
        ev.paused = true;
        EventBus::instance().publish("process.pause", ev);
    } else if (cmd == "resume") {
        std::cout << "[processCmd] resume received" << std::endl;
        app_->setRunState(AppModel::Running);
        app_->setLastEvent("Resumed.");
        wolif::event::PauseEvent ev;
        ev.paused = false;
        EventBus::instance().publish("process.pause", ev);
    } else if (cmd == "stop") {
        std::cout << "[processCmd] stop received, publishing estop event" << std::endl;
        app_->setStep(0);
        app_->setUnit("-");
        app_->setRunState(AppModel::Idle);
        app_->setLastEvent("Stopped.");
        // Publish estop event directly - ProcessUnit subscribes and will abort
        wolif::event::EstopEvent ev;
        ev.active = true;
        EventBus::instance().publish("estop.state", ev);
        std::cout << "[processCmd] estop event published" << std::endl;
    } else if (cmd == "role") {
        app_->setRole(data);
        app_->setLastEvent("Role set: " + data);
    } else if (cmd == "tool_sel") {
        qDebug() << "[cmd] tool_sel" << data << "-> setSel" << data.toInt();
        rack_->setSel(data.toInt());
    } else if (cmd == "tool_in" || cmd == "tool_out") {
        const bool ok = rack_->op(cmd == "tool_in" ? "in" : "out");
        app_->setLastEvent(ok ? QString("Tool slot %1 %2")
                                    .arg(rack_->sel + 1)
                                    .arg(cmd == "tool_in" ? "in" : "out")
                              : "Tool magazine busy.");
    } else if (cmd == "tool_allin") {
        rack_->allIn();
        app_->setLastEvent("All tools in: 24/24.");
    } else if (cmd == "flow_sel") {
        recipe_->setSel(data.toInt());
    } else if (cmd == "flow_move") {
        recipe_->move(data.toInt());
        app_->setLastEvent("Recipe step moved.");
    } else if (cmd == "flow_del") {
        recipe_->remove();
        app_->setLastEvent("Recipe step removed.");
    } else if (cmd == "flow_save") {
        const int sep = data.indexOf('|');
        recipe_->save(data.left(sep), data.mid(sep + 1));
        app_->setLastEvent("Recipe saved, will commit via recipe.committed.");
    } else if (cmd == "traj_sel") {
        traj_->setSel(data.toInt());
        app_->setLastEvent("Trajectory: " + traj_->names.value(data.toInt()));
    } else if (cmd == "pwm") {
        dev_->setMotor("pwm", data.toDouble());
        app_->setLastEvent("PWM set: " + data + "%");
    } else if (cmd == "pwm_stop") {
        dev_->setMotor("pwm", 0.0);
        app_->setLastEvent("Spindle PWM stopped.");
    } else if (cmd == "log_level") {
        log_->setFilter(data);
    } else if (cmd == "nav") {
        app_->setLastEvent("Navigated.");
    }
}

void Controller::heartbeat() {
    ++beat_;
    // MVC: publish motor telemetry event, Model subscribes and updates itself
    wolif::event::MotorTelemetryEvent ev;
    ev.voltage = jitter(228.0, 2.0);
    ev.current = jitter(1.2, 0.15);
    ev.rpm = jitter(1420.0, 30.0);
    ev.temp = jitter(46.0, 2.0);
    EventBus::instance().publish("motor.telemetry", ev);

    // Periodic temperature warning.
    if (beat_ % 14 == 0) {
        log_->append("WARN", "FLEXIV", "Spindle temp high.");
    }
}

void Controller::pushLog() {
    const auto& s = kSeed[log_->counter % kSeedN];
    log_->append(QString::fromLatin1(s.level),
                 QString::fromLatin1(s.source),
                 QString::fromLatin1(s.msg));

    // Also publish on sys.log so backend can subscribe.
    wolif::event::SysLogEvent ev;
    ev.level = s.level;
    ev.source = s.source;
    ev.message = s.msg;
    EventBus::instance().publish(wolif::event::topic::kSysLog, ev);
}


void Controller::tick() {
    // Runs every 100ms on main thread.
    // EventBus subscriptions already update Model via Qt signals,
    // so we don't need to do anything here unless we want polling.
}

}  // namespace hmi
}  // namespace wolif
