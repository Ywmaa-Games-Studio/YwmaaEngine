#pragma once

#include "defines.h"
#include "memory/allocator.h"
#include "net/net_tls.h"

#if defined(YPLATFORM_NONE) && !defined(YNET_DISABLED)
#define YNET_DISABLED 1
#endif

#define NET_HTTP_DEFAULT_TIMEOUT_MS 15000U
#define NET_HTTP_DEFAULT_MAX_HEADER_BYTES (64U * 1024U)
#define NET_HTTP_DEFAULT_MAX_BODY_BYTES (16U * 1024U * 1024U)
#define NET_HTTP_DEFAULT_MAX_CONCURRENT 16U

#define NET_URL_SCHEME_MAX 16U
#define NET_URL_HOST_MAX 256U
#define NET_URL_PATH_MAX 2048U

typedef struct NET_HTTP_REQUEST_ID {
    u32 index;
    u32 generation;
} NET_HTTP_REQUEST_ID;

#define NET_HTTP_REQUEST_ID_INVALID ((NET_HTTP_REQUEST_ID){0, 0})

static inline b8 net_http_request_id_is_valid(NET_HTTP_REQUEST_ID id) {
    return id.generation != 0;
}

static inline b8 net_http_request_id_equals(NET_HTTP_REQUEST_ID a, NET_HTTP_REQUEST_ID b) {
    return a.index == b.index && a.generation == b.generation;
}

typedef enum NET_HTTP_METHOD {
    NET_HTTP_GET = 0,
    NET_HTTP_POST = 1,
    NET_HTTP_PUT = 2,
    NET_HTTP_DELETE = 3,
    NET_HTTP_HEAD = 4,
    NET_HTTP_PATCH = 5,
} NET_HTTP_METHOD;

typedef enum NET_HTTP_STATUS {
    NET_HTTP_OK = 0,
    NET_HTTP_PENDING = 1,
    NET_HTTP_CANCELLED = 2,
    NET_HTTP_ERR_INVALID = -1,
    NET_HTTP_ERR_UNSUPPORTED = -2,
    NET_HTTP_ERR_NO_MEMORY = -3,
    NET_HTTP_ERR_QUEUE_FULL = -4,
    NET_HTTP_ERR_DNS = -5,
    NET_HTTP_ERR_CONNECT = -6,
    NET_HTTP_ERR_TLS = -7,
    NET_HTTP_ERR_CERT_VERIFY = -8,
    NET_HTTP_ERR_TIMEOUT = -9,
    NET_HTTP_ERR_PROTOCOL = -10,
    NET_HTTP_ERR_RESPONSE_TOO_LARGE = -11,
    NET_HTTP_ERR_IO = -12,
} NET_HTTP_STATUS;

typedef struct NET_URL {
    char scheme[NET_URL_SCHEME_MAX];
    char host[NET_URL_HOST_MAX];
    char path[NET_URL_PATH_MAX];  // Includes leading '/' and optional '?query' (fragment stripped).
    u16 port;
    b8 is_tls;
    b8 is_ipv6_literal;
} NET_URL;

typedef struct NET_HTTP_HEADER {
    const char* name;
    const char* value;
} NET_HTTP_HEADER;

typedef struct NET_HTTP_RESPONSE_HEADER {
    char* name;
    char* value;
    u32 name_len;
    u32 value_len;
} NET_HTTP_RESPONSE_HEADER;

typedef struct NET_HTTP_REQUEST_DESC {
    NET_HTTP_METHOD method;
    const char* url;
    const NET_HTTP_HEADER* headers;
    u32 header_count;
    const void* body;
    u32 body_size;
    u32 timeout_ms;               // 0 => NET_HTTP_DEFAULT_TIMEOUT_MS
    u32 max_header_bytes;         // 0 => NET_HTTP_DEFAULT_MAX_HEADER_BYTES
    u32 max_response_bytes;       // 0 => NET_HTTP_DEFAULT_MAX_BODY_BYTES
    NET_TLS_VERIFY_MODE tls_verify_mode;  // 0 => NET_TLS_VERIFY_DEFAULT (verified)
    const char* ca_pem;           // Optional custom CA bundle (PEM)
    u32 ca_pem_size;
    const char* ca_file_path;     // Optional path to CA bundle file
    const u8* pinned_cert_sha256; // Optional 32-byte leaf cert SHA-256 pin
} NET_HTTP_REQUEST_DESC;

typedef struct NET_HTTP_RESPONSE {
    NET_HTTP_REQUEST_ID request_id;
    NET_HTTP_STATUS status;
    i32 http_status_code;         // e.g. 200, 404 (0 if request failed before receiving status line)
    NET_HTTP_RESPONSE_HEADER* headers;
    u32 header_count;
    u8* body;                     // Always NUL-terminated at body[body_size] when body != NULL.
    u32 body_size;
    u32 body_capacity;
    ALLOCATOR allocator;
    u32 header_alloc_bytes;
} NET_HTTP_RESPONSE;

typedef struct NET_HTTP_CLIENT_CONFIG {
    u32 max_concurrent_requests;  // 0 => NET_HTTP_DEFAULT_MAX_CONCURRENT
    u32 job_owner_tag;            // Optional job_system owner_tag
    ALLOCATOR allocator;          // Zero-init => engine heap with MEMORY_TAG_NET
} NET_HTTP_CLIENT_CONFIG;

typedef struct NET_HTTP_CLIENT NET_HTTP_CLIENT;

// ---------------------------------------------------------------------------
// Incremental HTTP/1.1 response parser (pure C, exposed for unit testing)
// ---------------------------------------------------------------------------

typedef enum NET_HTTP_PARSE_STATE {
    NET_HTTP_PARSE_HEADERS = 0,
    NET_HTTP_PARSE_BODY_FIXED = 1,
    NET_HTTP_PARSE_BODY_CHUNK_SIZE = 2,
    NET_HTTP_PARSE_BODY_CHUNK_DATA = 3,
    NET_HTTP_PARSE_BODY_CHUNK_CRLF = 4,
    NET_HTTP_PARSE_BODY_TRAILERS = 5,
    NET_HTTP_PARSE_BODY_EOF = 6,
    NET_HTTP_PARSE_DONE = 7,
    NET_HTTP_PARSE_ERROR = 8,
} NET_HTTP_PARSE_STATE;

typedef struct NET_HTTP_PARSER {
    ALLOCATOR allocator;
    NET_HTTP_PARSE_STATE state;
    NET_HTTP_STATUS error;
    u32 max_header_bytes;
    u32 max_body_bytes;
    b8 expect_no_body;
    b8 has_content_length;
    b8 is_chunked;
    u64 content_length;
    u64 body_bytes_remaining;
    u64 chunk_bytes_remaining;
    char* raw_headers;
    u32 raw_headers_len;
    u32 raw_headers_cap;
    char line_buf[128];
    u32 line_len;
    b8 crlf_expect_lf;
    NET_HTTP_RESPONSE response;
} NET_HTTP_PARSER;

/** @brief Parses an http://, https://, ws://, or wss:// URL into structured components. Rejects CR/LF. */
YAPI b8 net_http_parse_url(const char* url, NET_URL* out_url);

/** @brief Serializes an HTTP/1.1 request (rejects CR/LF header injection; auto-adds Host & Content-Length). */
YAPI NET_HTTP_STATUS net_http_serialize_request(
    const NET_HTTP_REQUEST_DESC* desc,
    const NET_URL* parsed_url,
    char* out_buf,
    u32 capacity,
    u32* out_size);

/** @brief Initializes an incremental HTTP/1.1 response parser. */
YAPI b8 net_http_parser_init(
    NET_HTTP_PARSER* parser,
    const ALLOCATOR* allocator,
    u32 max_header_bytes,
    u32 max_body_bytes,
    b8 is_head_request);

/** @brief Releases all memory owned by a parser (including any un-taken response). */
YAPI void net_http_parser_destroy(NET_HTTP_PARSER* parser);

/** @brief Feeds bytes into the parser. Returns NET_HTTP_PENDING, NET_HTTP_OK (done), or an error. */
YAPI NET_HTTP_STATUS net_http_parser_feed(NET_HTTP_PARSER* parser, const void* data, u32 size);

/** @brief Signals transport EOF; completes EOF-delimited bodies or returns NET_HTTP_ERR_PROTOCOL if truncated. */
YAPI NET_HTTP_STATUS net_http_parser_finish_eof(NET_HTTP_PARSER* parser);

/** @brief Transfers ownership of the parsed response to out_response (caller frees via net_http_response_destroy). */
YAPI b8 net_http_parser_take_response(NET_HTTP_PARSER* parser, NET_HTTP_RESPONSE* out_response);

// ---------------------------------------------------------------------------
// Async HTTP/HTTPS client API
// ---------------------------------------------------------------------------

/** @brief Returns true when async HTTP/HTTPS client is compiled in and available. */
YAPI b8 net_http_is_available(void);

/** @brief Creates an async HTTP/HTTPS client (runs on job_system I/O pool on native, fetch() on Web). */
YAPI NET_HTTP_CLIENT* net_http_client_create(const NET_HTTP_CLIENT_CONFIG* config);

/** @brief Cancels all in-flight requests, waits for I/O workers, and destroys the client. */
YAPI void net_http_client_destroy(NET_HTTP_CLIENT* client);

/** @brief Queues an asynchronous HTTP/HTTPS request without blocking the calling thread. */
YAPI NET_HTTP_REQUEST_ID net_http_request(NET_HTTP_CLIENT* client, const NET_HTTP_REQUEST_DESC* desc);

/** @brief Requests cooperative cancellation of an in-flight request. */
YAPI void net_http_cancel(NET_HTTP_CLIENT* client, NET_HTTP_REQUEST_ID req_id);

/** @brief Returns current status for a generational request handle. */
YAPI NET_HTTP_STATUS net_http_request_status(const NET_HTTP_CLIENT* client, NET_HTTP_REQUEST_ID req_id);

/** @brief Advances poll-driven requests (when no I/O worker pool is active or on Web) without blocking. */
YAPI void net_http_poll(NET_HTTP_CLIENT* client);

/** @brief Pops the next completed response. Returns true if out_response was populated (destroy with net_http_response_destroy). */
YAPI b8 net_http_poll_response(NET_HTTP_CLIENT* client, NET_HTTP_RESPONSE* out_response);

/** @brief Frees all memory owned by a NET_HTTP_RESPONSE. */
YAPI void net_http_response_destroy(NET_HTTP_RESPONSE* response);

/** @brief Case-insensitive header lookup on a completed response. Returns NULL if absent. */
YAPI const char* net_http_response_header(const NET_HTTP_RESPONSE* response, const char* name);
