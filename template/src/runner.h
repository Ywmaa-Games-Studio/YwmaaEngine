#pragma once
// Standalone Export Template runner: boots strictly from game.ypak (+ optional prebuilt game_lib).
// Zero editor_lib dependency; compiles cleanly with both -Druntime-importers=true and -Druntime-importers=false.

#include <defines.h>

i32 template_run_prepare(const char* pak_path, const char* exe_dir, const char* scene_override);
