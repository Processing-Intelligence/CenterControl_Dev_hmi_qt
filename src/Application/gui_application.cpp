/**
 * @file gui_application.cpp
 * @brief GUI application: real MainWindow with full MVC stack.
 */
#include <iostream>
#include "Application/gui_application.h"

#include <QApplication>
#include <QFile>

#include "mainwindow.h"
#include "mvc/models.h"
#include "mvc/controller.h"

#include "Scheduler/command.h"

namespace wolif {
namespace app {

void GuiApplication::run() {
    std::cout << "[gui] starting..." << std::endl;

    // Wait for user to click Start button in GUI
    std::cout << "[gui] ready, waiting for user command..." << std::endl;

    // QApplication must be created BEFORE any QWidget
    std::cout << "[gui] creating QApplication..." << std::endl;
    int argc = 0;
    char* argv[] = {nullptr};
    QApplication app(argc, argv);

    // Load QSS stylesheet
    QFile qss(QString::fromUtf8(":/styles.qss"));
    if (!qss.exists()) {
        // fallback: try file path
        qss.setFileName(QString::fromUtf8("/home/wolif_ae012/CenterControl/CenterControl/ui/hmi_qt/src/styles.qss"));
    }
    if (qss.open(QFile::ReadOnly)) {
        app.setStyleSheet(QString::fromUtf8(qss.readAll()));
        std::cout << "[gui] QSS stylesheet loaded" << std::endl;
    } else {
        std::cout << "[gui] WARNING: QSS not found, using default style" << std::endl;
    }


    // Build MVC stack
    std::cout << "[gui] building MVC..." << std::endl;
    hmi::AppModel app_model;
    hmi::RecipeModel recipe_model;
    hmi::ToolRackModel rack_model;
    hmi::DeviceModel dev_model;
    hmi::TrajectoryModel traj_model;
    hmi::LogModel log_model;

    hmi::Controller controller(&app_model, &recipe_model, &rack_model,
                              &dev_model, &traj_model, &log_model,
                              scheduler_.get());

    // Create and show main window
    std::cout << "[gui] creating MainWindow..." << std::endl;
    MainWindow win(&app_model, &recipe_model, &rack_model,
                   &dev_model, &traj_model, &log_model,
                   &controller);
    win.showMaximized();

    // Run Qt event loop
    std::cout << "[gui] Qt event loop running..." << std::endl;
    app.exec();

    std::cout << "[gui] Qt event loop ended" << std::endl;
}

} // namespace app
} // namespace wolif
