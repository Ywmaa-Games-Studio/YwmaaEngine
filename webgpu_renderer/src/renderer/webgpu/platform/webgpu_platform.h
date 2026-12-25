#pragma once

#include <defines.h>
#include <platform/platform.h>

#include "renderer/webgpu/webgpu_types.inl"

struct PLATFORM_STATE;
struct WEBGPU_CONTEXT;

b8 platform_create_webgpu_surface(struct WEBGPU_CONTEXT* context, PLATFORM_WINDOW window, WGPUSurface* out_surface);
