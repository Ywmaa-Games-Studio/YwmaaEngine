#pragma once

// Plugin-private mbedTLS threading mutex layout (opaque pointer to C++ std::mutex).
typedef struct mbedtls_threading_mutex_t {
    void* impl;
} mbedtls_threading_mutex_t;
