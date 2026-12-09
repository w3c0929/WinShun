#pragma once

namespace ws {

// The launcher's tabs, as its own Scope (Q_ENUM: Launcher.All…, five values,
// 应用 among them) — for headers that only forward-declare Launcher and so
// cannot name the nested enum (App::toggleLauncher's tab to open at). The
// two are kept equal by a static_assert in Launcher.h.
enum class TabScope : int { All = 0, Files = 1, Content = 2, Folders = 3, Apps = 4 };

} // namespace ws
