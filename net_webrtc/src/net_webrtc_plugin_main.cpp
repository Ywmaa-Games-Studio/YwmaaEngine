#include "net/net_webrtc_plugin.h"

#include <rtc/rtc.hpp>

#include <mbedtls/entropy.h>
#include <mbedtls/threading.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <variant>

#if defined(_WIN32)
#include <windows.h>
#include <bcrypt.h>
#elif defined(__APPLE__) || defined(__ANDROID__)
#include <stdlib.h>
#elif defined(__linux__)
#include <sys/random.h>
#endif

namespace {

std::atomic<PFN_net_webrtc_random> g_random_fn{nullptr};
std::once_flag g_init_once;

void rtc_mutex_init(mbedtls_threading_mutex_t* mutex) {
    if (!mutex) return;
    mutex->impl = new (std::nothrow) std::mutex();
}

void rtc_mutex_free(mbedtls_threading_mutex_t* mutex) {
    if (!mutex || !mutex->impl) return;
    delete static_cast<std::mutex*>(mutex->impl);
    mutex->impl = nullptr;
}

int rtc_mutex_lock(mbedtls_threading_mutex_t* mutex) {
    if (!mutex || !mutex->impl) return MBEDTLS_ERR_THREADING_BAD_INPUT_DATA;
    static_cast<std::mutex*>(mutex->impl)->lock();
    return 0;
}

int rtc_mutex_unlock(mbedtls_threading_mutex_t* mutex) {
    if (!mutex || !mutex->impl) return MBEDTLS_ERR_THREADING_BAD_INPUT_DATA;
    static_cast<std::mutex*>(mutex->impl)->unlock();
    return 0;
}

void ensure_runtime_init() {
    std::call_once(g_init_once, []() {
        mbedtls_threading_set_alt(rtc_mutex_init, rtc_mutex_free, rtc_mutex_lock, rtc_mutex_unlock);
        rtc::InitLogger(rtc::LogLevel::None);
    });
}

bool os_random_fallback(unsigned char* out, size_t len) {
    if (len == 0) return true;
#if defined(_WIN32)
    return BCryptGenRandom(nullptr, out, static_cast<ULONG>(len), BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#elif defined(__APPLE__) || defined(__ANDROID__)
    arc4random_buf(out, len);
    return true;
#elif defined(__linux__)
    size_t off = 0;
    while (off < len) {
        ssize_t n = getrandom(out + off, len - off, 0);
        if (n < 0) return false;
        off += static_cast<size_t>(n);
    }
    return true;
#else
    (void)out;
    return false;
#endif
}

struct PeerWrapper {
    std::shared_ptr<rtc::PeerConnection> pc;
    std::shared_ptr<rtc::DataChannel> dc;
    std::mutex dc_mutex;
    std::atomic<bool> closed{false};
    NET_WEBRTC_PEER_CALLBACKS callbacks{};
};

struct PeerHandle {
    std::shared_ptr<PeerWrapper> impl;
};

void emit_signal(const std::shared_ptr<PeerWrapper>& pw, NET_WEBRTC_SIGNAL_EVENT_TYPE type, const char* payload, const char* mid) {
    if (pw->closed.load(std::memory_order_acquire)) return;
    if (pw->callbacks.on_signal) {
        pw->callbacks.on_signal(pw->callbacks.user_data, type, payload ? payload : "", mid ? mid : "");
    }
}

void emit_state(const std::shared_ptr<PeerWrapper>& pw, NET_PEER_STATE state) {
    if (pw->closed.load(std::memory_order_acquire)) return;
    if (pw->callbacks.on_state) {
        pw->callbacks.on_state(pw->callbacks.user_data, state);
    }
}

void attach_data_channel(const std::shared_ptr<PeerWrapper>& pw, std::shared_ptr<rtc::DataChannel> dc) {
    {
        std::lock_guard<std::mutex> lock(pw->dc_mutex);
        pw->dc = dc;
    }

    dc->onOpen([pw]() {
        emit_state(pw, NET_PEER_CONNECTED);
    });

    dc->onClosed([pw]() {
        emit_state(pw, NET_PEER_DISCONNECTED);
    });

    dc->onMessage([pw](rtc::message_variant data) {
        if (pw->closed.load(std::memory_order_acquire) || !pw->callbacks.on_message) return;
        if (auto* bin = std::get_if<rtc::binary>(&data)) {
            if (!bin->empty()) {
                pw->callbacks.on_message(
                    pw->callbacks.user_data,
                    reinterpret_cast<const u8*>(bin->data()),
                    static_cast<u32>(bin->size()));
            }
        } else if (auto* str = std::get_if<std::string>(&data)) {
            if (!str->empty()) {
                pw->callbacks.on_message(
                    pw->callbacks.user_data,
                    reinterpret_cast<const u8*>(str->data()),
                    static_cast<u32>(str->size()));
            }
        }
    });

    if (dc->isOpen()) {
        emit_state(pw, NET_PEER_CONNECTED);
    }
}

void webrtc_set_random(PFN_net_webrtc_random fn) {
    g_random_fn.store(fn, std::memory_order_release);
}

void* webrtc_peer_create(const NET_WEBRTC_PEER_CREATE_PARAMS* params, const NET_WEBRTC_PEER_CALLBACKS* callbacks) {
    if (!params || !callbacks) return nullptr;
    ensure_runtime_init();

    try {
        rtc::Configuration cfg;
        if (params->ice_server_urls && params->ice_server_count > 0) {
            for (u32 i = 0; i < params->ice_server_count; ++i) {
                if (!params->ice_server_urls[i] || params->ice_server_urls[i][0] == '\0') continue;
                rtc::IceServer server(params->ice_server_urls[i]);
                if (params->ice_usernames && params->ice_usernames[i] && params->ice_usernames[i][0] != '\0') {
                    server.username = params->ice_usernames[i];
                }
                if (params->ice_credentials && params->ice_credentials[i] && params->ice_credentials[i][0] != '\0') {
                    server.password = params->ice_credentials[i];
                }
                cfg.iceServers.push_back(std::move(server));
            }
        }
        if (params->max_packet_size > 0) {
            cfg.maxMessageSize = static_cast<size_t>(params->max_packet_size);
        }

        auto pw = std::make_shared<PeerWrapper>();
        pw->callbacks = *callbacks;
        pw->pc = std::make_shared<rtc::PeerConnection>(cfg);

        pw->pc->onLocalDescription([pw](rtc::Description desc) {
            NET_WEBRTC_SIGNAL_EVENT_TYPE type = (desc.type() == rtc::Description::Type::Offer)
                                                    ? NET_WEBRTC_SIG_LOCAL_OFFER
                                                    : NET_WEBRTC_SIG_LOCAL_ANSWER;
            std::string sdp = std::string(desc);
            emit_signal(pw, type, sdp.c_str(), "");
        });

        pw->pc->onLocalCandidate([pw](rtc::Candidate cand) {
            std::string cand_str = std::string(cand);
            std::string mid = cand.mid();
            emit_signal(pw, NET_WEBRTC_SIG_LOCAL_ICE, cand_str.c_str(), mid.c_str());
        });

        pw->pc->onGatheringStateChange([pw](rtc::PeerConnection::GatheringState state) {
            if (state == rtc::PeerConnection::GatheringState::Complete) {
                emit_signal(pw, NET_WEBRTC_SIG_ICE_GATHERING_DONE, "", "");
            }
        });

        pw->pc->onStateChange([pw](rtc::PeerConnection::State state) {
            if (state == rtc::PeerConnection::State::Disconnected) {
                emit_state(pw, NET_PEER_DISCONNECTING);
            } else if (state == rtc::PeerConnection::State::Failed || state == rtc::PeerConnection::State::Closed) {
                emit_state(pw, NET_PEER_DISCONNECTED);
            }
        });

        if (params->is_offerer) {
            rtc::DataChannelInit init;
            init.reliability.unordered = !params->ordered;
            if (params->max_retransmits >= 0) {
                init.reliability.maxRetransmits = static_cast<unsigned int>(params->max_retransmits);
            } else if (params->max_packet_lifetime_ms >= 0) {
                init.reliability.maxPacketLifeTime = std::chrono::milliseconds(params->max_packet_lifetime_ms);
            }
            const char* label = (params->channel_label && params->channel_label[0] != '\0') ? params->channel_label : "ynet";
            auto dc = pw->pc->createDataChannel(label, init);
            attach_data_channel(pw, std::move(dc));
        } else {
            pw->pc->onDataChannel([pw](std::shared_ptr<rtc::DataChannel> dc) {
                if (pw->closed.load(std::memory_order_acquire)) return;
                attach_data_channel(pw, std::move(dc));
            });
        }

        return new (std::nothrow) PeerHandle{std::move(pw)};
    } catch (...) {
        return nullptr;
    }
}

void webrtc_peer_destroy(void* peer_handle) {
    auto* holder = static_cast<PeerHandle*>(peer_handle);
    if (!holder) return;
    std::shared_ptr<PeerWrapper> pw = std::move(holder->impl);
    delete holder;
    if (!pw) return;
    pw->closed.store(true, std::memory_order_release);

    std::shared_ptr<rtc::DataChannel> dc;
    {
        std::lock_guard<std::mutex> lock(pw->dc_mutex);
        dc = std::move(pw->dc);
    }
    if (dc) {
        try {
            dc->resetCallbacks();
            dc->close();
        } catch (...) {
        }
        dc.reset();
    }
    if (pw->pc) {
        try {
            pw->pc->resetCallbacks();
            pw->pc->close();
        } catch (...) {
        }
        pw->pc.reset();
    }
}

b8 webrtc_peer_set_remote_description(void* peer_handle, b8 is_offer, const char* sdp) {
    auto* holder = static_cast<PeerHandle*>(peer_handle);
    if (!holder || !holder->impl || !holder->impl->pc || !sdp || sdp[0] == '\0') return false;
    try {
        rtc::Description desc(sdp, is_offer ? rtc::Description::Type::Offer : rtc::Description::Type::Answer);
        holder->impl->pc->setRemoteDescription(std::move(desc));
        return true;
    } catch (...) {
        return false;
    }
}

b8 webrtc_peer_add_remote_candidate(void* peer_handle, const char* candidate, const char* mid) {
    auto* holder = static_cast<PeerHandle*>(peer_handle);
    if (!holder || !holder->impl || !holder->impl->pc || !candidate || candidate[0] == '\0') return false;
    try {
        rtc::Candidate cand(candidate, mid ? mid : "");
        holder->impl->pc->addRemoteCandidate(std::move(cand));
        return true;
    } catch (...) {
        return false;
    }
}

NET_TRANSPORT_RESULT webrtc_peer_send(void* peer_handle, const void* data, u32 size) {
    auto* holder = static_cast<PeerHandle*>(peer_handle);
    if (!holder || !holder->impl || !data || size == 0) return NET_TRANSPORT_ERR_INVALID;
    std::shared_ptr<rtc::DataChannel> dc;
    {
        std::lock_guard<std::mutex> lock(holder->impl->dc_mutex);
        dc = holder->impl->dc;
    }
    if (!dc) return NET_TRANSPORT_WOULD_BLOCK;
    if (!dc->isOpen()) return NET_TRANSPORT_ERR_DISCONNECTED;
    try {
        bool ok = dc->send(reinterpret_cast<const std::byte*>(data), static_cast<size_t>(size));
        return ok ? NET_TRANSPORT_OK : NET_TRANSPORT_ERR_DISCONNECTED;
    } catch (...) {
        return NET_TRANSPORT_ERR_IO;
    }
}

void webrtc_peer_close(void* peer_handle) {
    auto* holder = static_cast<PeerHandle*>(peer_handle);
    if (!holder || !holder->impl) return;
    std::shared_ptr<rtc::DataChannel> dc;
    {
        std::lock_guard<std::mutex> lock(holder->impl->dc_mutex);
        dc = holder->impl->dc;
    }
    if (dc) {
        try {
            dc->close();
        } catch (...) {
        }
    }
    if (holder->impl->pc) {
        try {
            holder->impl->pc->close();
        } catch (...) {
        }
    }
}

void webrtc_runtime_cleanup() {
    try {
        rtc::Cleanup().wait();
    } catch (...) {
    }
}

}  // namespace

extern "C" int mbedtls_hardware_poll(void* data, unsigned char* output, size_t len, size_t* olen) {
    (void)data;
    if (olen) *olen = 0;
    if (!output && len > 0) return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;

    PFN_net_webrtc_random fn = g_random_fn.load(std::memory_order_acquire);
    bool ok = fn ? (fn(output, static_cast<u32>(len)) != 0) : os_random_fallback(output, len);
    if (!ok) return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
    if (olen) *olen = len;
    return 0;
}

extern "C" YAPI b8 net_webrtc_create(void* out_interface) {
    if (!out_interface) return false;
    auto* plugin = static_cast<NET_WEBRTC_PLUGIN*>(out_interface);
    plugin->version = NET_WEBRTC_PLUGIN_VERSION;
    plugin->name = "net_webrtc";
    plugin->set_random = webrtc_set_random;
    plugin->peer_create = webrtc_peer_create;
    plugin->peer_destroy = webrtc_peer_destroy;
    plugin->peer_set_remote_description = webrtc_peer_set_remote_description;
    plugin->peer_add_remote_candidate = webrtc_peer_add_remote_candidate;
    plugin->peer_send = webrtc_peer_send;
    plugin->peer_close = webrtc_peer_close;
    plugin->runtime_cleanup = webrtc_runtime_cleanup;
    return true;
}
