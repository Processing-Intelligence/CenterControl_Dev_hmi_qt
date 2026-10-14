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

#include <QApplication>
#include <QFile>
#include <QMetaObject>
#include <QString>

#include "mainwindow.h"
#include "mvc/models.h"
#include "mvc/controller.h"
#include "production_record.h"

namespace wolif {
namespace app {

void GuiApplication::run() {
    std::cout << "[gui] starting..." << std::endl;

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

    hmi::Controller controller(&app_model, &recipe_model, &rack_model,
                              &dev_model, &traj_model, &log_model,
                              scheduler_.get());

    // In offline/stub mode, no real driver publishes telemetry/logs. Start
    // the shim timers so the UI has something to show. In production builds
    // with real hardware, leave these off; drivers will publish real events.
#ifdef WOLIF_OFFLINE
    controller.startSim();
#endif

    MainWindow win(&app_model, &recipe_model, &rack_model,
                   &dev_model, &traj_model, &log_model,
                   &controller);
    win.setWindowTitle(QString::fromUtf8("CenterControl HMI"));
    win.resize(1280, 860);
    win.show();
    win.raise();
    win.activateWindow();
    std::cout << "[gui] main window shown" << std::endl;

    std::cout << "[gui] Qt event loop running..." << std::endl;
    app.exec();

    std::cout << "[gui] Qt event loop ended" << std::endl;
}

} // namespace app
} // namespace wolif
