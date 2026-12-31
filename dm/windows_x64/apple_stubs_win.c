// Windows x64 stand-ins for Apple/Android-only optional hooks (cheats, capture, perf counters, ADPF).
// SPDX-License-Identifier: MIT
#include "dm.h"
#include "nvn_obj.h"
#include "build_stamp.h"

int thread_selfcounts(int type, void *buf, size_t nbytes) { (void)type; memset(buf, 0, nbytes); return -1; }
void dm_cheats_init(void) {}
void dm_cheats_present(void) {}
void dm_cheats_exit(void) {}
int dm_cheats_found(void) { return 0; }
int dm_cheats_ncheats(void) { return 0; }
int dm_cheats_master(void) { return 0; }
int dm_cheats_safe(void) { return 0; }
const char *dm_cheat_name_at(int i) { (void)i; return NULL; }
int dm_cheat_kind_at(int i) { (void)i; return 2; }
int dm_cheat_on_at(int i) { (void)i; return 0; }
void dm_sysprof_start(void) {}
int front_fullscreen_handoff(void) { return -1; }
int dm_net_is_open(int fd) { (void)fd; return 0; }

void nvn_cap_submit(int n, const uint64_t *handles) { (void)n; (void)handles; }
void nvn_cap_present(const tex_t *t, const int crop[4]) { (void)t; (void)crop; }
void nvn_cap_queue(uint64_t serial, int waits) { (void)serial; (void)waits; }

void dm_module_text_fixup(module_t *m) { (void)m; }
void dm_ue_dynres_tick(void) {}
const char *dm_build_commit(void) { return DM_BUILD_COMMIT; }

// Android-specific telemetry hooks called by gfx_vk.c (no-ops on desktop Windows x64)
void dm_android_hint_thread(int32_t tid) { (void)tid; }
void dm_android_place_thread(int done) { (void)done; }
void dm_android_hint_frame(uint64_t work_ns, const int32_t *tids, int n, uint64_t hold_ns, int thermal) {
    (void)work_ns; (void)tids; (void)n; (void)hold_ns; (void)thermal;
}
int dm_thermal_now(void) { return 0; }
int dm_android_suspend_signal(void) { return 0; }
void dm_diag_samplers_start(void) {}
#include "front.h"
int front_user_select(const front_user *users, int count, int allow_create, int allow_skip) {
    if (count > 0 && users) return users[0].slot;
    if (allow_skip) return FRONT_USER_SKIP;
    if (allow_create) return FRONT_USER_CREATE;
    return -1;
}
int front_screen_capable_fps(void) { return front_screen_max_fps(); }

// Offline network transport stubs (hle_net_backend.c / hle_net_resolve.c / hle_ldn.c use Darwin/POSIX sockets; DM_NETWORK stays off on Windows x64)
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

// Offline nn::ssl backend stubs (hle_ssl_apple.m uses Apple SecTrust/Network; DM_NETWORK=online stays off on Windows x64)
#include "ssl_backend.h"
uint32_t dm_ssl_finalize(void) { return DM_SSL_OK; }
uint32_t dm_ssl_context_create(void *object, unsigned version) { (void)object; (void)version; return DM_SSL_FAIL; }
uint32_t dm_ssl_context_destroy(void *object) { (void)object; return DM_SSL_OK; }
uint32_t dm_ssl_context_id(void *object, uint64_t *out) { (void)object; if (out) *out = 0; return DM_SSL_FAIL; }
uint32_t dm_ssl_import_server(void *object, uint64_t *id, const void *bytes, unsigned size, int format) { (void)object; if (id) *id = 0; (void)bytes; (void)size; (void)format; return DM_SSL_FAIL; }
uint32_t dm_ssl_import_client(void *object, uint64_t *id, const void *bytes, unsigned size, const char *password, unsigned password_size) { (void)object; if (id) *id = 0; (void)bytes; (void)size; (void)password; (void)password_size; return DM_SSL_FAIL; }
uint32_t dm_ssl_remove_pki(void *object, uint64_t id) { (void)object; (void)id; return DM_SSL_FAIL; }
uint32_t dm_ssl_connection_create(void *object, void *context) { (void)object; (void)context; return DM_SSL_FAIL; }
uint32_t dm_ssl_connection_destroy(void *object) { (void)object; return DM_SSL_OK; }
uint32_t dm_ssl_connection_id(void *object, uint64_t *out, bool context) { (void)object; if (out) *out = 0; (void)context; return DM_SSL_FAIL; }
uint32_t dm_ssl_set_socket(void *object, int socket) { (void)object; (void)socket; return DM_SSL_FAIL; }
uint32_t dm_ssl_get_socket(void *object, int *out) { (void)object; if (out) *out = -1; return DM_SSL_FAIL; }
uint32_t dm_ssl_set_hostname(void *object, const char *name, unsigned size) { (void)object; (void)name; (void)size; return DM_SSL_FAIL; }
uint32_t dm_ssl_get_hostname(void *object, char *out, unsigned *size, unsigned capacity) { (void)object; (void)out; if (size) *size = 0; (void)capacity; return DM_SSL_FAIL; }
uint32_t dm_ssl_set_value(void *object, int property, unsigned value) { (void)object; (void)property; (void)value; return DM_SSL_FAIL; }
uint32_t dm_ssl_get_value(void *object, int property, unsigned *out) { (void)object; (void)property; if (out) *out = 0; return DM_SSL_FAIL; }
uint32_t dm_ssl_set_option(void *object, int option, unsigned value) { (void)object; (void)option; (void)value; return DM_SSL_FAIL; }
uint32_t dm_ssl_get_option(void *object, void *out_bool, int option) { (void)object; (void)out_bool; (void)option; return DM_SSL_FAIL; }
uint32_t dm_ssl_handshake(void *object) { (void)object; return DM_SSL_FAIL; }
uint32_t dm_ssl_handshake_certs(void *object, unsigned *size, unsigned *count, void *buffer, unsigned capacity, bool registered_buffer) { (void)object; if (size) *size = 0; if (count) *count = 0; (void)buffer; (void)capacity; (void)registered_buffer; return DM_SSL_FAIL; }
uint32_t dm_ssl_set_cert_buffer(void *object, void *buffer, unsigned capacity) { (void)object; (void)buffer; (void)capacity; return DM_SSL_FAIL; }
uint32_t dm_ssl_needed_cert_size(void *object, unsigned *out) { (void)object; if (out) *out = 0; return DM_SSL_FAIL; }
uint32_t dm_ssl_cipher_info(void *object, void *out) { (void)object; (void)out; return DM_SSL_FAIL; }
uint32_t dm_ssl_read(void *object, void *buffer, int *out, unsigned capacity, bool peek) { (void)object; (void)buffer; if (out) *out = 0; (void)capacity; (void)peek; return DM_SSL_FAIL; }
uint32_t dm_ssl_write(void *object, const void *buffer, int *out, unsigned size) { (void)object; (void)buffer; if (out) *out = 0; (void)size; return DM_SSL_FAIL; }
uint32_t dm_ssl_pending(void *object, int *out) { (void)object; if (out) *out = 0; return DM_SSL_FAIL; }
uint32_t dm_ssl_poll(void *object, unsigned *out, const unsigned *events, unsigned timeout_ms) { (void)object; if (out) *out = 0; (void)events; (void)timeout_ms; return DM_SSL_FAIL; }
uint32_t dm_ssl_last_error(void *object, uint32_t *out, bool verify) { (void)object; if (out) *out = 0; (void)verify; return DM_SSL_FAIL; }
uint32_t dm_ssl_set_alpn(void *object, const uint8_t *data, unsigned size) { (void)object; (void)data; (void)size; return DM_SSL_FAIL; }
uint32_t dm_ssl_get_alpn(void *object, unsigned *state, uint8_t *buffer, unsigned *size, unsigned capacity) { (void)object; if (state) *state = 0; (void)buffer; if (size) *size = 0; (void)capacity; return DM_SSL_FAIL; }
uint32_t dm_ssl_cert_detail(void *out, const void *buffer, unsigned index) { (void)out; (void)buffer; (void)index; return DM_SSL_FAIL; }
