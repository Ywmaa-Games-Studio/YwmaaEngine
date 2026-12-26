#pragma once
// miniaudio 0.11.26 (https://github.com/mackron/miniaudio, public domain or MIT-0), unchanged. Include this instead of
// miniaudio.h, so every file sees the same options. Only devices and decoders are used: mixing and effects are the engine's
// own. OGG Vorbis is decoded by stb_vorbis 1.25 (https://github.com/nothings/stb, public domain or MIT), also unchanged.

#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE

// PipeWire is reached through its PulseAudio or ALSA side.
#define MA_ENABLE_ONLY_SPECIFIC_BACKENDS
#define MA_ENABLE_PULSEAUDIO
#define MA_ENABLE_ALSA
#define MA_ENABLE_WASAPI
#define MA_ENABLE_COREAUDIO
#define MA_ENABLE_AAUDIO
#define MA_ENABLE_OPENSL
#define MA_ENABLE_WEBAUDIO

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#include "miniaudio.h"
#pragma clang diagnostic pop
