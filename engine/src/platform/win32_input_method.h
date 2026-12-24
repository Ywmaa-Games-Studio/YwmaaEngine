/**
 * @file win32_input_method.h
 * @brief Input methods on Windows, through IMM (WM_IME_*), which the newer ones speak as well.
 * Internal to the platform layer.
 */
#pragma once

#include "defines.h"

#if YPLATFORM_WINDOWS

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

/** @brief Off until a text field has focus, so the game gets all keys. */
void win32_input_method_start(HWND window);
void win32_input_method_stop(void);
/** @brief For every message. True if it is done with, and the window procedure returns out_result. */
b8 win32_input_method_message(HWND window, UINT message, WPARAM w_param, LPARAM l_param, LRESULT* out_result);

#endif
