#pragma once

#include "defines.h"
#include "net/net_transport.h"

#if defined(YPLATFORM_NONE) && !defined(YNET_DISABLED)
#define YNET_DISABLED 1
#endif

#define NET_WEBRTC_PLUGIN_VERSION 1U

typedef enum NET_WEBRTC_SIGNAL_EVENT_TYPE {
    NET_WEBRTC_SIG_NONE = 0,
    NET_WEBRTC_SIG_LOCAL_OFFER = 1,
    NET_WEBRTC_SIG_LOCAL_ANSWER = 2,
    NET_WEBRTC_SIG_LOCAL_ICE = 3,
    NET_WEBRTC_SIG_ICE_GATHERING_DONE = 4,
} NET_WEBRTC_SIGNAL_EVENT_TYPE;

typedef b8 (*PFN_net_webrtc_random)(u8* out, u32 size);

typedef struct NET_WEBRTC_PEER_CREATE_PARAMS {
    const char* const* ice_server_urls;
    const char* const* ice_usernames;
    const char* const* ice_credentials;
    u32 ice_server_count;
    const char* channel_label;
    b8 ordered;
    i32 max_retransmits;        // -1 for unlimited / unset
    i32 max_packet_lifetime_ms; // -1 for unlimited / unset
    u32 max_packet_size;
    b8 is_offerer;
} NET_WEBRTC_PEER_CREATE_PARAMS;

typedef void (*PFN_net_webrtc_on_signal)(
    void* user_data,
    NET_WEBRTC_SIGNAL_EVENT_TYPE type,
    const char* sdp_or_candidate,
    const char* mid);

typedef void (*PFN_net_webrtc_on_state)(void* user_data, NET_PEER_STATE state);

typedef void (*PFN_net_webrtc_on_message)(void* user_data, const u8* data, u32 size);

typedef struct NET_WEBRTC_PEER_CALLBACKS {
    void* user_data;
    PFN_net_webrtc_on_signal on_signal;
    PFN_net_webrtc_on_state on_state;
    PFN_net_webrtc_on_message on_message;
} NET_WEBRTC_PEER_CALLBACKS;

typedef struct NET_WEBRTC_PLUGIN {
    u32 version;
    const char* name;
    void (*set_random)(PFN_net_webrtc_random fn);
    void* (*peer_create)(const NET_WEBRTC_PEER_CREATE_PARAMS* params, const NET_WEBRTC_PEER_CALLBACKS* callbacks);
    void (*peer_destroy)(void* peer_handle);
    b8 (*peer_set_remote_description)(void* peer_handle, b8 is_offer, const char* sdp);
    b8 (*peer_add_remote_candidate)(void* peer_handle, const char* candidate, const char* mid);
    NET_TRANSPORT_RESULT (*peer_send)(void* peer_handle, const void* data, u32 size);
    void (*peer_close)(void* peer_handle);
    void (*runtime_cleanup)(void);
} NET_WEBRTC_PLUGIN;
