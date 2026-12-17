#pragma once
// Dual-pane SFTP browser, transfer queue, conflict detection and file modals.

#include "workspace_widgets.hpp"

namespace jianssh::ui {

void watch_transfer_conflicts(WorkspaceState& state, const app::WorkspaceModel& m);
void draw_files_view(FrameContext& ctx, UiKit& kit, const app::SessionView& s);
void draw_file_dialogs(FrameContext& ctx, UiKit& kit);

} // namespace jianssh::ui
