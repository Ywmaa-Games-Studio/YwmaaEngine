#pragma once
// What project.yproj's game_lib is: the component types of the example scenes, for the editor, and the code that brings them to life
// in `ywmaa --run`. The testbed itself uses the same types and functions, with its own input (game_world.c).

#include <defines.h>

struct YWORLD;

b8 game_library_types_register(struct YWORLD* world);
