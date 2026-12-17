#pragma once
// Core workspace modal sheets (device editor, connect, confirmations, settings,
// paste preview, password challenge and host-key trust verification).

#include "workspace_widgets.hpp"

namespace jianssh::ui {

void draw_core_dialogs(FrameContext& ctx, UiKit& kit);

} // namespace jianssh::ui
