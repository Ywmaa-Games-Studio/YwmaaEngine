#pragma once

/** @brief The versions of test/game_lib, which the build made. Without them, the tests of the game library do nothing. */
void editor_file_libraries_set(int count, char** paths);
void editor_file_register_tests(void);
