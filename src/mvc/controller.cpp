/*
 * Copyright (c) 2026 Wolif
 * All rights reserved.
 */
#include "controller.h"
#include "models.h"

#include "Process/process_flow.h"
#include "Process/process_flow_factory.h"
#include "Scheduler/scheduler.h"
#include "Scheduler/command.h"
#include "Event/event_bus.h"
#include "production_record.h"

#include <QDebug>
#include <QDateTime>
#include <QtGlobal>
#include <cmath>
#include <iostream>
#include <random>

using wolif::event::EventBus;

namespace {

// Offline telemetry jitter generator.
std::mt19937 rng(20261017);
double jitter(double base, double amp) {
    std::uniform_real_distribution<double> d(-amp, amp);
    return base + d(rng);
}

// No synthetic log seeds: real log lines come from sys.log events published
// by the backend. The offline shim only publishes motor.telemetry for the gauges.

// Map a device name to the DeviceModel row index.
int deviceIndex(const std::string& name) {
    if (name == "PLC")          return 0;
    if (name == "flexiv")       return 1;
    if (name == "srlink")       return 2;
    return 3;
}

std::string unitIdToStepName(int id) {
    switch (id) {
        case 1: return "精定位";
        case 2: return "粗定位";
        case 3: return "旋转";
        case 4: return "打磨";
        case 5: return "切割";
        case 6: return "换刀";
        case 7: return "刀检";
        case 8: return "翻面";
        case 9: return "完工";
        default: return "step_" + std::to_string(id);
    }
}

std::vector<std::string> flowStepSequence(
        const std::shared_ptr<wolif::process::ProcessFlowBase>& flow) {
    std::vector<std::string> out;
    if (!flow) return out;
    for (int id : flow->unitIds()) out.push_back(unitIdToStepName(id));
    return out;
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

    currentFlow_ = std::make_shared<wolif::process::FullProcessFlow>();

    // --- Cross-thread signal wiring (GUI thread receives all of these) ---
    connect(this, &Controller::processStateRequested,
            this, &Controller::onProcessState);
    connect(this, &Controller::processNodeRequested,
            this, &Controller::onProcessNode);
    connect(this, &Controller::deviceOnlineRequested,
            this, &Controller::onDeviceOnline);
    connect(this, &Controller::deviceOfflineRequested,
            this, &Controller::onDeviceOffline);
    connect(this, &Controller::estopRequested,
            this, &Controller::onEstop);
    connect(this, &Controller::sysLogRequested,
            this, &Controller::onSysLog);
    connect(this, &Controller::telemetryRequested,
            dev_, &DeviceModel::applyTelemetry);
    connect(this, &Controller::uiCmdRequested,
            this, &Controller::onUiCmd);
    connect(this, &Controller::toolChangeRequested,
            this, &Controller::onToolChange);
    connect(this, &Controller::recipeLoadedRequested,
            this, &Controller::onRecipeLoaded);
    connect(this, &Controller::configSnapshotRequested,
            this, &Controller::onConfigSnapshot);
    connect(this, &Controller::configSavedRequested,
            this, &Controller::onConfigSaved);

    // ---- EventBus subscriptions. Each lambda runs on the EventBus dispatcher
    // thread (after EventBus::start()). They MUST NOT touch QObject state;
    // they only emit Qt signals, which Qt queues onto the GUI thread. ----

    // ui.cmd: external modules / View can dispatch commands by publishing.
    sub_ui_cmd_ = EventBus::instance().subscribe<wolif::event::UiCmdEvent>(
        wolif::event::topic::kUiCmd,
        [this](const wolif::event::UiCmdEvent& e) {
            emit uiCmdRequested(QString::fromStdString(e.cmd),
                               QString::fromStdString(e.data));
        });

    sub_dev_online_ = EventBus::instance().subscribe<wolif::event::DeviceOnlineEvent>(
        wolif::event::topic::kDeviceOnline,
        [this](const wolif::event::DeviceOnlineEvent& e) {
            emit deviceOnlineRequested(QString::fromStdString(e.device),
                                       QString::fromStdString(e.ip));
        });

    sub_dev_offline_ = EventBus::instance().subscribe<wolif::event::DeviceOfflineEvent>(
        wolif::event::topic::kDeviceOffline,
        [this](const wolif::event::DeviceOfflineEvent& e) {
            emit deviceOfflineRequested(QString::fromStdString(e.device),
                                        QString::fromStdString(e.reason));
        });

    sub_process_ = EventBus::instance().subscribe<wolif::event::ProcessStateEvent>(
        "process.*",
        [this](const wolif::event::ProcessStateEvent& e) {
            emit processStateRequested(QString::fromStdString(e.unit),
                                       e.state, e.data);
        });

    sub_process_node_ = EventBus::instance().subscribe<wolif::event::NodeStateEvent>(
        "process.*",
        [this](const wolif::event::NodeStateEvent& e) {
            emit processNodeRequested(QString::fromStdString(e.unit),
                                      e.node_index, e.state, e.error_code);
        });

    sub_estop_ = EventBus::instance().subscribe<wolif::event::EstopEvent>(
        "estop.state",
        [this](const wolif::event::EstopEvent& e) {
            emit estopRequested(e.active);
        });

    // sys.log: mirror backend log lines into LogModel.
    sub_sys_log_ = EventBus::instance().subscribe<wolif::event::SysLogEvent>(
        wolif::event::topic::kSysLog,
        [this](const wolif::event::SysLogEvent& e) {
            emit sysLogRequested(QString::fromStdString(e.level),
                                 QString::fromStdString(e.source),
                                 QString::fromStdString(e.message));
        });

    // motor.telemetry: forward to DeviceModel on GUI thread.
    sub_telemetry_ = EventBus::instance().subscribe<wolif::event::MotorTelemetryEvent>(
        wolif::event::MotorTelemetryEvent::kTopic,
        [this](const wolif::event::MotorTelemetryEvent& e) {
            emit telemetryRequested(e.voltage, e.current, e.rpm, e.temp);
        });

    // tool.change.changed: drive ToolRackModel.
    sub_tool_change_ = EventBus::instance().subscribe<wolif::event::ToolChangeEvent>(
        wolif::event::ToolChangeEvent::kTopic,
        [this](const wolif::event::ToolChangeEvent& e) {
            emit toolChangeRequested(e.tool_pos, e.success);
        });

    // recipe.committed / recipe.loaded: refresh RecipeModel.
    sub_recipe_ = EventBus::instance().subscribe<wolif::event::RecipeCommittedEvent>(
        wolif::event::RecipeCommittedEvent::kTopic,
        [this](const wolif::event::RecipeCommittedEvent& e) {
            emit recipeLoadedRequested(QString::fromStdString(e.name), e.version);
        });
    EventBus::instance().subscribe<wolif::event::RecipeLoadedEvent>(
        wolif::event::RecipeLoadedEvent::kTopic,
        [this](const wolif::event::RecipeLoadedEvent& e) {
            emit recipeLoadedRequested(QString::fromStdString(e.file), 0);
        });

    // error.raised: forward to LogModel as ERROR entries.
    EventBus::instance().subscribe<wolif::event::ErrorEvent>(
        wolif::event::topic::kErrorRaised,
        [this](const wolif::event::ErrorEvent& e) {
            const char* tag = e.severity >= (int)wolif::event::ErrorSeverity::Fatal ? "FATAL"
                            : e.severity == (int)wolif::event::ErrorSeverity::Error ? "ERROR" : "WARN";
            log_->append(QString::fromUtf8(tag),
                         QString::fromStdString(e.source),
                         QString::fromStdString(e.message));
        });

    // config.snapshot: backend pushes config JSON to UI.
    sub_config_snap_ = EventBus::instance().subscribe<wolif::event::ConfigSnapshotEvent>(
        wolif::event::ConfigSnapshotEvent::kTopic,
        [this](const wolif::event::ConfigSnapshotEvent& e) {
            emit configSnapshotRequested(QString::fromStdString(e.json));
        });
    sub_config_saved_ = EventBus::instance().subscribe<wolif::event::ConfigSavedEvent>(
        wolif::event::ConfigSavedEvent::kTopic,
        [this](const wolif::event::ConfigSavedEvent& e) {
            emit configSavedRequested(e.ok, QString::fromStdString(e.message));
        });

    // Ask backend for current config on startup.
    EventBus::instance().publish(wolif::event::topic::kConfigRead,
                                wolif::event::ConfigReadEvent{});

    // Timers (offline shim only).
    heartbeatTimer_ = new QTimer(this);
    heartbeatTimer_->setInterval(2000);
    connect(heartbeatTimer_, &QTimer::timeout, this, &Controller::heartbeat);

    logTimer_ = new QTimer(this);
    logTimer_->setInterval(2500);
    connect(logTimer_, &QTimer::timeout, this, &Controller::pushLog);

    // Ask backend to re-publish all registered device methods.
    EventBus::instance().publish(wolif::event::topic::kRequestMethods,
                                wolif::event::RequestMethodsEvent{});

    // Populate RecipeModel from the default flow so P3 isn't empty on startup.
    if (currentFlow_) {
        QStringList n, d;
        for (int id : currentFlow_->unitIds()) {
            n << QString::fromStdString(unitIdToStepName(id));
            d << QString::number(id);
        }
        recipe_->setSteps(n, d);
        app_->totalSteps = currentFlow_->totalSteps();
    }
}

Controller::~Controller() = default;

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
    app_->totalSteps = currentFlow_ ? currentFlow_->totalSteps() : 0;
    app_->setStep(0);
    app_->setUnit("-");
    app_->setRunState(AppModel::Idle);
    // Rebuild recipe step list from the flow.
    if (currentFlow_) {
        QStringList n, d;
        for (int id : currentFlow_->unitIds()) {
            n << QString::fromStdString(unitIdToStepName(id));
            d << QString::number(id);
        }
        recipe_->setSteps(n, d);
    }
    app_->setLastEvent(QString("Recipe: %1").arg(recipe));
}

void Controller::handleCmd(const QString& cmd, const QString& data) {
    // Publish on the bus so external modules see the same command stream.
    wolif::event::UiCmdEvent ev;
    ev.cmd = cmd.toStdString();
    ev.data = data.toStdString();
    ev.source = "hmi";
    EventBus::instance().publish(wolif::event::topic::kUiCmd, ev);
}

// ---- GUI-thread handlers (all run on the main thread) -------------------

void Controller::onUiCmd(const QString& cmd, const QString& data) {
    processCmd(cmd, data);
}

void Controller::onProcessState(const QString& unit, int state, int data) {
    QString status;
    switch (state) {
        case 1:  // RUNNING
            app_->setUnit(unit);
            app_->setRunState(AppModel::Running);
            status = QString("▶ Running: %1").arg(unit);
            app_->setLastEvent(status);
            log_->append("INFO", "PROCESS", status);
            break;
        case 2: {  // SUCCESS
            app_->setStep(app_->step + 1);
            status = QString("✓ Done: %1 (%2/%3)")
                         .arg(unit).arg(app_->step).arg(app_->totalSteps);
            app_->setLastEvent(status);
            log_->append("INFO", "PROCESS", status);
            if (app_->step >= app_->totalSteps) {
                app_->setRunState(AppModel::Idle);
                const QString allDone = "✓ All units finished.";
                app_->setLastEvent(allDone);
                log_->append("INFO", "PROCESS", allDone);

                wolif::event::ProcessFinishedEvent fin;
                fin.success = true;
                fin.process_name = currentFlow_ ? currentFlow_->name() : "完整工艺流程";
                fin.sequence = flowStepSequence(currentFlow_);
                if (processStarted_) {
                    fin.total_duration_sec = static_cast<int32_t>(
                        std::chrono::duration_cast<std::chrono::seconds>(
                            std::chrono::steady_clock::now() - processStart_).count());
                }
                EventBus::instance().publish(
                    wolif::event::topic::kProcessAllFinished, fin);

                app_->setStep(0);
                app_->setUnit("-");
                processStarted_ = false;
            }
            break;
        }
        case 3: {  // FAILED
            app_->setRunState(AppModel::Idle);
            status = QString("✗ FAILED: %1 (code=%2)").arg(unit).arg(data);
            app_->setLastEvent(status);
            log_->append("ERROR", "PROCESS", status);

            wolif::event::ProcessFinishedEvent fin;
            fin.success = false;
            fin.process_name = currentFlow_ ? currentFlow_->name() : "完整工艺流程";
            fin.sequence = flowStepSequence(currentFlow_);
            fin.error_code = std::to_string(data);
            fin.error_msg = unit.toStdString() + " failed (code=" + std::to_string(data) + ")";
            if (processStarted_) {
                fin.total_duration_sec = static_cast<int32_t>(
                    std::chrono::duration_cast<std::chrono::seconds>(
                        std::chrono::steady_clock::now() - processStart_).count());
            }
            EventBus::instance().publish(
                wolif::event::topic::kProcessAllFinished, fin);
            processStarted_ = false;
            break;
        }
        case 4:  // ABORTED
            app_->setRunState(AppModel::Idle);
            status = QString("✗ Aborted: %1").arg(unit);
            app_->setLastEvent(status);
            log_->append("WARN", "PROCESS", status);
            processStarted_ = false;
            break;
        default:
            break;
    }
}

void Controller::onProcessNode(const QString& unit, int nodeIdx, int state, int errCode) {
    Q_UNUSED(unit);
    QString status;
    switch (state) {
        case 1:  status = QString("  └─ Node %1 running...").arg(nodeIdx);
                 log_->append("INFO", "NODE", status); break;
        case 2:  status = QString("  └─ Node %1 done ✓").arg(nodeIdx);
                 log_->append("INFO", "NODE", status); break;
        case 3:  status = QString("  └─ Node %1 FAILED (code=%2) ✗").arg(nodeIdx).arg(errCode);
                 log_->append("ERROR", "NODE", status); break;
        default: break;
    }
}

void Controller::onDeviceOnline(const QString& device, const QString& ip) {
    const int idx = deviceIndex(device.toStdString());
    dev_->setDevState(idx, device, "ok");
    app_->setLastEvent(QString("%1 online at %2").arg(device, ip));
}

void Controller::onDeviceOffline(const QString& device, const QString& reason) {
    const int idx = deviceIndex(device.toStdString());
    dev_->setDevState(idx, device, "off");
    app_->setLastEvent(QString("%1 offline: %2").arg(device, reason));
}

void Controller::onEstop(bool active) {
    if (!active) return;
    app_->setStep(0);
    app_->setUnit("");
    app_->setRunState(AppModel::Idle);
    processStarted_ = false;
    std::cout << "[Controller] Estop received, progress reset to 0" << std::endl;
}

void Controller::onSysLog(const QString& level, const QString& source, const QString& message) {
    log_->append(level, source, message);
}

void Controller::onToolChange(int toolPos, bool success) {
    rack_->applyToolChanged(toolPos, success);
    if (success) {
        app_->setLastEvent(QString("换刀完成：刀位 %1").arg(toolPos + 1));
    }
}

void Controller::onRecipeLoaded(const QString& name, int version) {
    if (currentFlow_) {
        QStringList n, d;
        for (int id : currentFlow_->unitIds()) {
            n << QString::fromStdString(unitIdToStepName(id));
            d << QString::number(id);
        }
        recipe_->setSteps(n, d);
    }
    app_->setLastEvent(QString("Recipe: %1 (v%2)").arg(name).arg(version));
}

void Controller::onConfigSnapshot(const QString& json) {
    // Forward to MainWindow; MainWindow::onConfigSnapshot() populates the form.
    emit configSnapshotForwarded(json);
}

void Controller::onConfigSaved(bool ok, const QString& message) {
    app_->setLastEvent(ok ? QString("配置已保存: %1").arg(message)
                          : QString("保存失败: %1").arg(message));
}

// ---- Command processing (GUI thread) ------------------------------------

void Controller::processCmd(const QString& cmd, const QString& data) {
    if (cmd == "start") {
        app_->setStep(0);
        app_->setRunState(AppModel::Running);
        app_->setLastEvent("Started, running full process flow...");
        processStart_ = std::chrono::steady_clock::now();
        processStarted_ = true;
        if (scheduler_ && currentFlow_) {
            auto c = std::make_shared<scheduler::RunProcessCommand>();
            c->process_list = currentFlow_->unitIds();
            std::cout << "[processCmd] submitting RunProcessCommand with "
                      << c->process_list.size() << " units" << std::endl;
            scheduler_->submit(c);
        } else {
            std::cout << "[processCmd] scheduler_ null or no flow; offline-only UI state"
                      << std::endl;
        }
    } else if (cmd == "pause") {
        app_->setRunState(AppModel::Paused);
        app_->setLastEvent(QString("Paused at step %1/%2")
                               .arg(app_->step).arg(app_->totalSteps));
        wolif::event::PauseEvent ev;
        ev.paused = true;
        EventBus::instance().publish("process.pause", ev);
    } else if (cmd == "resume") {
        app_->setRunState(AppModel::Running);
        app_->setLastEvent("Resumed.");
        wolif::event::PauseEvent ev;
        ev.paused = false;
        EventBus::instance().publish("process.pause", ev);
    } else if (cmd == "stop") {
        app_->setStep(0);
        app_->setUnit("-");
        app_->setRunState(AppModel::Idle);
        app_->setLastEvent("Stopped.");
        processStarted_ = false;
        wolif::event::EstopEvent ev;
        ev.active = true;
        ev.source = "hmi";
        EventBus::instance().publish("estop.state", ev);
    } else if (cmd == "role") {
        app_->setRole(data);
        app_->setLastEvent("Role set: " + data);
    } else if (cmd == "tool_sel") {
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
    } else if (cmd == "config_save") {
        // data is a JSON string collected from the P5 form.
        wolif::event::ConfigSaveEvent ev;
        ev.json = data.toStdString();
        EventBus::instance().publish(wolif::event::topic::kConfigSave, ev);
    } else if (cmd == "config_read") {
        EventBus::instance().publish(wolif::event::topic::kConfigRead,
                                    wolif::event::ConfigReadEvent{});
    }
}

// ---- Offline shim timers -------------------------------------------------

void Controller::heartbeat() {
    ++beat_;
    wolif::event::MotorTelemetryEvent ev;
    ev.voltage = jitter(228.0, 2.0);
    ev.current = jitter(1.2, 0.15);
    ev.rpm = jitter(1420.0, 30.0);
    ev.temp = jitter(46.0, 2.0);
    ev.source = "offline-shim";
    EventBus::instance().publish("motor.telemetry", ev);

    if (beat_ % 14 == 0) {
        log_->append("WARN", "FLEXIV", "Spindle temp high.");
    }
}

void Controller::pushLog() {
    // No synthetic log lines. Real logs arrive via sys.log events.
}

}  // namespace hmi
}  // namespace wolif
