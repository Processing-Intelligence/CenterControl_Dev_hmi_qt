/**
 * @file gui_application.h
 * @brief GUI application: starts Qt event loop on top of control base.
 */
#ifndef __WOLIF_UI_GUI_APPLICATION_H__
#define __WOLIF_UI_GUI_APPLICATION_H__

#include "Application/application_base.h"

namespace wolif {
namespace app {

class GuiApplication : public ApplicationBase {
public:
    void run() override;
};

} // namespace app
} // namespace wolif

#endif
