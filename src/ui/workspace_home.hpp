#pragma once
// Home workbench toolbar and single-screen welcome page ("欢迎卡片") component.

#include "workspace_widgets.hpp"

namespace jianssh::ui {

void draw_home_toolbar(FrameContext& ctx, UiKit& kit, float header_width);
void draw_welcome_page(FrameContext& ctx, UiKit& kit);

} // namespace jianssh::ui
