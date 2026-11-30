/**
 * @file gui_application.h
 * @brief GUI application: starts Qt event loop on top of control base.
 */
#ifndef __WOLIF_UI_GUI_APPLICATION_H__
#define __WOLIF_UI_GUI_APPLICATION_H__

#include <memory>
#include "Application/application_base.h"

namespace wolif {
namespace vision { class DetectionService; }

namespace app {

class GuiApplication : public ApplicationBase {
public:
    GuiApplication();
    ~GuiApplication();   // declared here, defined in .cpp where DetectionService is complete
    void run() override;
    void shutdown() override;

private:
    std::unique_ptr<vision::DetectionService> detection_service_;
};

} // namespace app
} // namespace wolif

#endif