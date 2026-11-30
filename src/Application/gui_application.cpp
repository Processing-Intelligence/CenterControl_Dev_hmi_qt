/**
 * @file gui_application.cpp
 * @brief GUI application: real MainWindow with full MVC stack.
 *
 * Lifecycle is driven by the top-level main():
 *   app.init()  -> ApplicationBase starts EventBus, devices, scheduler.
 *   app.run()   -> creates QApplication, MVC stack, MainWindow, enters Qt loop.
 *   app.shutdown() -> stops scheduler and EventBus.
 */
#include <iostream>
#include <functional>

#include "Application/gui_application.h"
#include "vision/detection_service.h"
#include "Config/AppConfig.h"

#include <QApplication>
#include <QFile>
#include <QMetaObject>
#include <QScreen>
#include <QString>

#include "mainwindow.h"
#include "mvc/models.h"
#include "mvc/controller.h"
#include "production_record.h"

namespace wolif {
namespace app {

GuiApplication::GuiApplication() = default;
GuiApplication::~GuiApplication() = default;

void GuiApplication::run() {
    std::cout << "[gui] starting..." << std::endl;

    // Start object detection service (subscribes to camera frames, publishes
    // vision.detected events). Must be after EventBus + camera driver init.
    {
        vision::DetectionServiceConfig cfg;
        // ONNX model path comes from runtime config (config.json -> Vision).
        // Missing model file is non-fatal: the service retries loading at
        // runtime every 2 s, so the model can be dropped in later.
        cfg.model_path = wolif::config::AppConfig::Instance().vision().detection_model;
        cfg.conf_thresh = 0.15f;  // lower threshold for Mono8 low-light
        cfg.input_size = 640;
        detection_service_ = std::make_unique<vision::DetectionService>(cfg);
        detection_service_->start();
        std::cout << "[gui] detection service started" << std::endl;
    }

    // WSLg: Wayland integration is flaky; default to xcb unless caller set it.
    if (!qgetenv("QT_QPA_PLATFORM")[0]) {
        qputenv("QT_QPA_PLATFORM", "xcb");
    }

    // QApplication must be created BEFORE any QWidget. Provide a legal argv
    // (argc=1, argv[0]="cc") so we don't hit UB.
    static char arg0[] = "cc";
    static char* argv[] = { arg0 };
    int argc = 1;
    QApplication app(argc, argv);

    // Load QSS stylesheet from Qt resource.
    QFile qss(QString::fromUtf8(":/styles.qss"));
    if (qss.open(QFile::ReadOnly)) {
        app.setStyleSheet(QString::fromUtf8(qss.readAll()));
        std::cout << "[gui] QSS stylesheet loaded" << std::endl;
    } else {
        std::cout << "[gui] WARNING: QSS not found, using default style" << std::endl;
    }

    // Build MVC stack (scheduler_ is owned by ApplicationBase).
    hmi::AppModel app_model;
    hmi::RecipeModel recipe_model;
    hmi::ToolRackModel rack_model;
    hmi::DeviceModel dev_model;
    hmi::TrajectoryModel traj_model;
    hmi::LogModel log_model;
    hmi::CameraModel cam_model;   // 相机帧缓存区（vision.frame 广播写入）
    hmi::ProfileModel profile_model;  // 线扫轮廓缓存（srlink.profile.committed 写入）

    hmi::Controller controller(&app_model, &recipe_model, &rack_model,
                              &dev_model, &traj_model, &log_model,
                              &cam_model, &profile_model,
                              scheduler_.get());

    // In offline/stub mode, no real driver publishes telemetry/logs. Start
    // the shim timers so the UI has something to show. In production builds
    // with real hardware, leave these off; drivers will publish real events.
#ifdef WOLIF_OFFLINE
    controller.startSim();
#endif

    MainWindow win(&app_model, &recipe_model, &rack_model,
                   &dev_model, &traj_model, &log_model,
                   &cam_model, &profile_model,
                   &controller);
    win.setWindowTitle(QString::fromUtf8("CenterControl HMI"));
    // 自适应显示屏：按屏幕可用区域的 92% 初始化并居中；拿不到屏幕信息时退回固定尺寸
    if (QScreen* sc = QApplication::primaryScreen()) {
        const QRect avail = sc->availableGeometry();
        win.resize(int(avail.width() * 0.92), int(avail.height() * 0.92));
        win.move(avail.center() - win.rect().center());
    } else {
        win.resize(1280, 860);
    }
    win.setMinimumSize(1024, 680);   // 下限：避免小屏/窄窗口下布局挤压
    win.show();
    win.raise();
    win.activateWindow();
    std::cout << "[gui] main window shown" << std::endl;

    std::cout << "[gui] Qt event loop running..." << std::endl;
    app.exec();

    std::cout << "[gui] Qt event loop ended" << std::endl;
}

void GuiApplication::shutdown() {
    // Stop detection service BEFORE base shutdown (which stops EventBus).
    if (detection_service_) {
        std::cout << "[gui] stopping detection service..." << std::endl;
        detection_service_->stop();
        detection_service_.reset();
        std::cout << "[gui] detection service stopped" << std::endl;
    }
    ApplicationBase::shutdown();
}

} // namespace app
} // namespace wolif