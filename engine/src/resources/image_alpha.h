#pragma once

#include "defines.h"

/** @brief Whether some of a picture file is see-through. Reads the whole picture. False if it can't be read. */
YAPI b8 image_file_has_transparency(const char* path);
