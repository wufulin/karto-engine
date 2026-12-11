// Darwin-only interfaces the shared sources call that have no Android counterpart yet; each says what is missing.
#include "dm.h"
// thread_selfcounts (libSystem private): the calling thread's {instructions, cycles}. Android would need perf_event_open, which apps may not have: zeros
int thread_selfcounts(int type, void *buf, size_t nbytes) { (void)type; memset(buf, 0, nbytes); return -1; }

// Not built for Android yet (CMakeLists.txt). The cheat engine (hle_cheats.c) needs blocks and dispatch queues: no cheats are applied
void dm_cheats_init(void) {}
void dm_cheats_present(void) {}
void dm_cheats_exit(void) {}
// Frame capture (nvn_capture.inc, included by nvn_mtl.m): DM_NVN_CAPTURE is a Metal replay tool
#include "nvn_obj.h"
void nvn_cap_submit(int n, const uint64_t *handles) { (void)n; (void)handles; }
void nvn_cap_present(const tex_t *t, const int crop[4]) { (void)t; (void)crop; }
void nvn_cap_queue(uint64_t serial, int waits) { (void)serial; (void)waits; }
void dm_diag_samplers_start(void) {}
#include "front.h"
int front_user_select(const front_user *users, int count, int allow_create, int allow_skip) {
    if (count > 0 && users) return users[0].slot;
    if (allow_skip) return FRONT_USER_SKIP;
    if (allow_create) return FRONT_USER_CREATE;
    return -1;
}
int front_screen_capable_fps(void) { return front_screen_max_fps(); }

// Offline network transport stubs (hle_net_backend.c / hle_net_resolve.c use Darwin kqueue/disconnectx/DNS-SD; DM_NETWORK stays off on Android)
#include "net_socket.h"
dm_net_mode_t dm_net_mode(void) { return DM_NET_OFF; }
int dm_net_enabled(void) { return 0; }
void dm_net_set_lan_hooks(const dm_lan_hooks_t *hooks) { (void)hooks; }
void dm_net_set_ldn_peers(dm_ldn_peers_fn fn) { (void)fn; }
unsigned dm_net_lan_peer_interface(uint32_t network_order_addr) { (void)network_order_addr; return 0; }
size_t dm_net_lan_peer_addresses(uint32_t *out, size_t capacity) { (void)out; (void)capacity; return 0; }
int dm_net_socket(int family, int type, int protocol) { (void)family; (void)type; (void)protocol; return -1; }
int dm_net_close(int fd) { (void)fd; return -1; }
int dm_net_bind(int fd, const void *addr, unsigned len) { (void)fd; (void)addr; (void)len; return -1; }
int dm_net_connect(int fd, const void *addr, unsigned len) { (void)fd; (void)addr; (void)len; return -1; }
int dm_net_listen(int fd, int backlog) { (void)fd; (void)backlog; return -1; }
int dm_net_accept(int fd, void *addr, unsigned *len) { (void)fd; (void)addr; (void)len; return -1; }
int dm_net_name(int fd, void *addr, unsigned *len, int peer) { (void)fd; (void)addr; (void)len; (void)peer; return -1; }
int dm_net_shutdown(int fd, int how) { (void)fd; (void)how; return -1; }
int dm_net_fcntl(int fd, int cmd, int value) { (void)fd; (void)cmd; (void)value; return -1; }
int dm_net_sockopt(int fd, int level, int option, void *value, unsigned *len, int set) { (void)fd; (void)level; (void)option; (void)value; (void)len; (void)set; return -1; }
long dm_net_recv(int fd, void *buf, unsigned long len, int flags, void *addr, unsigned *addrlen) { (void)fd; (void)buf; (void)len; (void)flags; (void)addr; (void)addrlen; return -1; }
long dm_net_send(int fd, const void *buf, unsigned long len, int flags, const void *addr, unsigned addrlen) { (void)fd; (void)buf; (void)len; (void)flags; (void)addr; (void)addrlen; return -1; }
int dm_net_eventfd(uint64_t initial, int flags) { (void)initial; (void)flags; return -1; }
int dm_net_eventfd_read(int fd, uint64_t *value) { (void)fd; (void)value; return -1; }
int dm_net_eventfd_write(int fd, uint64_t value) { (void)fd; (void)value; return -1; }
int dm_net_is_event(int fd) { (void)fd; return 0; }
int dm_net_poll(void *fds, uint64_t count, int timeout_ms) { (void)fds; (void)count; (void)timeout_ms; return 0; }
int dm_net_ipconfig(uint32_t *address, uint32_t *mask) { if (address) *address = 0; if (mask) *mask = 0; return -1; }
int dm_net_getaddrinfo(const char *host, const char *service, const void *hints, void **result, int layout) { (void)host; (void)service; (void)hints; if (result) *result = NULL; (void)layout; return 4; }
void dm_net_freeaddrinfo(void *result) { (void)result; }
const char *dm_net_gai_strerror(int code) { (void)code; return "offline"; }
void *dm_net_gethostbyname(const char *name, uint32_t cancel_id) { (void)name; (void)cancel_id; return NULL; }
uint32_t dm_net_request_cancel_handle(void) { return 0; }
int dm_net_cancel(uint32_t id) { (void)id; return 0; }
const dm_lan_hooks_t *dm_lan_hooks(void) { return NULL; }
