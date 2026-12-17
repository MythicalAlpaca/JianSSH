#pragma once
// Session chrome (tabs, session action bar, metrics strip) and global status bar.

#include "workspace_widgets.hpp"

namespace jianssh::ui {

void draw_session_tabs(FrameContext& ctx, UiKit& kit);
void draw_session_workspace(FrameContext& ctx, UiKit& kit, float header_width, float content_right);
void draw_status_bar(FrameContext& ctx, UiKit& kit);

} // namespace jianssh::ui
