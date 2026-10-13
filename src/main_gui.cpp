/**
 * @file main_gui.cpp
 * @brief Entry point for GUI application.
 */
#include "Application/gui_application.h"

int main(int argc, char* argv[]) {
    (void)argc; (void)argv;
    std::cout << "=== CenterControl GUI ===" << std::endl;

    wolif::app::GuiApplication app;
    app.init();
    app.run();
    app.shutdown();
    return 0;
}
