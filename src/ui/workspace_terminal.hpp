#pragma once
// Interactive libvterm terminal rendering and input component.

#include "workspace_widgets.hpp"

namespace jianssh::ui {

void draw_terminal_view(FrameContext& ctx, UiKit& kit, const app::SessionView& s);

} // namespace jianssh::ui
