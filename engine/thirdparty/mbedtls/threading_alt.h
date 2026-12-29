#pragma once

// Binary-compatible wrapper for engine/src/core/ymutex.h YMUTEX without pulling engine headers into mbedTLS.
typedef struct mbedtls_threading_mutex_t {
    void* internal_data;
    int is_valid;
} mbedtls_threading_mutex_t;
