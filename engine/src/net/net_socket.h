#pragma once

#include "defines.h"

#if defined(YPLATFORM_NONE) && !defined(YNET_DISABLED)
#define YNET_DISABLED 1
#endif

#define NET_ADDRESS_STR_MAX 64U
#define NET_SOCKET_INVALID_HANDLE (~(u64)0)

typedef enum NET_ADDR_FAMILY {
    NET_ADDR_NONE = 0,
    NET_ADDR_IPV4 = 1,
    NET_ADDR_IPV6 = 2,
} NET_ADDR_FAMILY;

typedef struct NET_ADDRESS {
    u8 family;
    u8 pad;
    u16 port;  // Host byte order
    union {
        u8 ipv4[4];
        u8 ipv6[16];
    } bytes;
} NET_ADDRESS;

typedef enum NET_SOCKET_RESULT {
    NET_SOCKET_OK = 0,
    NET_SOCKET_WOULD_BLOCK = 1,
    NET_SOCKET_ERR_INVALID = -1,
    NET_SOCKET_ERR_UNSUPPORTED = -2,
    NET_SOCKET_ERR_SYSTEM = -3,
    NET_SOCKET_ERR_ADDR_IN_USE = -4,
    NET_SOCKET_ERR_MSG_TOO_LARGE = -5,
    NET_SOCKET_ERR_CONN_RESET = -6,
} NET_SOCKET_RESULT;

typedef struct NET_SOCKET_CONFIG {
    NET_ADDRESS bind_address;
    b8 dual_stack;
    b8 reuse_address;
    u32 send_buffer_bytes;
    u32 recv_buffer_bytes;
} NET_SOCKET_CONFIG;

typedef struct NET_SOCKET {
    u64 handle;
    NET_ADDRESS local_address;
    u8 family;
    b8 dual_stack;
    b8 is_open;
} NET_SOCKET;

/** @brief Returns true when networking was compiled in (false with -Dnet=false or on YPLATFORM_NONE). */
YAPI b8 net_is_available(void);

/** @brief Returns true when native non-blocking UDP sockets are supported on this platform and build. */
YAPI b8 net_sockets_available(void);

/** @brief Initializes platform socket state (ref-counted; safe to call multiple times). */
YAPI b8 net_socket_system_init(void);

/** @brief Shuts down platform socket state when the matching refcount reaches zero. */
YAPI void net_socket_system_shutdown(void);

// Address helpers (pure C, zero OS socket dependencies).
YAPI b8 net_address_is_valid(const NET_ADDRESS* addr);
YAPI NET_ADDRESS net_address_ipv4(u8 a, u8 b, u8 c, u8 d, u16 port);
YAPI NET_ADDRESS net_address_any_v4(u16 port);
YAPI NET_ADDRESS net_address_any_v6(u16 port);
YAPI NET_ADDRESS net_address_loopback_v4(u16 port);
YAPI NET_ADDRESS net_address_loopback_v6(u16 port);
YAPI b8 net_address_is_ipv4_mapped_v6(const NET_ADDRESS* addr);
YAPI NET_ADDRESS net_address_normalize(NET_ADDRESS addr);
YAPI b8 net_address_equals(const NET_ADDRESS* a, const NET_ADDRESS* b);
YAPI u64 net_address_hash(const NET_ADDRESS* addr);
YAPI b8 net_address_parse(const char* str, NET_ADDRESS* out_addr);
YAPI b8 net_address_format(const NET_ADDRESS* addr, char* out_buf, u32 out_capacity);

// Non-blocking UDP socket operations.
YAPI NET_SOCKET_RESULT net_socket_open(const NET_SOCKET_CONFIG* config, NET_SOCKET* out_socket);
YAPI void net_socket_close(NET_SOCKET* sock);
YAPI b8 net_socket_is_open(const NET_SOCKET* sock);
YAPI NET_ADDRESS net_socket_local_address(const NET_SOCKET* sock);
YAPI NET_SOCKET_RESULT net_socket_send_to(NET_SOCKET* sock, const NET_ADDRESS* dest, const void* data, u32 size, u32* out_sent);
YAPI NET_SOCKET_RESULT net_socket_recv_from(NET_SOCKET* sock, void* out_data, u32 capacity, u32* out_size, NET_ADDRESS* out_from);
YAPI b8 net_socket_wait_readable(NET_SOCKET* sock, u32 timeout_ms);
