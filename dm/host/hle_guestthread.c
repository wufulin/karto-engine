// Host-initiated guest threads (host background work that calls the game's own allocator / locks, such as the movie player's, needs a complete SDK thread context).
// Approach: on a guest thread (e.g. before guest_main enters nnMain) call the SDK's nn::os::CreateThread / StartThread directly, with a host function as the entry --
// the thread is created by the SDK, so ThreadType, thread handle and TLS slots are all in place, and the game's malloc / nn::os locks work as usual (the lock tag word holds this thread's guest handle).
// Constraints: must be called on a guest thread (SDK thread creation goes through the SVC gate); not exposed to the game.
#include "hle.h"
#include <stdatomic.h>
typedef int (*create_fn)(void *tt, void (*fn)(void *), void *arg, void *stack, size_t size, int prio);
typedef void (*tt_fn)(void *tt);
static void *need(const char *n) { void *p = guest_sym(n); if (!p) die("host guest thread: missing symbol %s", n); return p; }
// an entry shim: first register the thread as host-created (hle_thread.c dm_yield_to_core_peers does not wait for them), then run fn
typedef struct { void (*fn)(void *); void *arg; int prio; } spawn_arg;
typedef struct { _Alignas(16) uint8_t tt[0x200]; void *stack_alloc; pthread_t host_pt; int is_host_pt; } host_thread;
void dm_thread_mark_host(void);
void dm_thread_register_host(int prio);
void dm_thread_exit_host(void);
static void spawn_tramp(void *p) { spawn_arg a = *(spawn_arg *)p; free(p); dm_thread_mark_host(); a.fn(a.arg); }
// 32-bit games: the helper is a host thread whose guest calls run on a 64 KiB stack in the 4 GiB window. The aux pool takes nothing back, so the stack of a helper that has ended goes to
// the next one
enum { STACK32 = 64 << 10 };
static uint32_t g_stack32_free[ARM32_AUX_SIZE / STACK32], g_stack32_nfree;   // as many as the pool can hold
static pthread_mutex_t g_stack32_mu = PTHREAD_MUTEX_INITIALIZER;
static uint32_t stack32_take(void) {
    pthread_mutex_lock(&g_stack32_mu);
    uint32_t s = g_stack32_nfree ? g_stack32_free[--g_stack32_nfree] : 0;
    pthread_mutex_unlock(&g_stack32_mu);
    return s ? s : arm32_alloc_aux(STACK32, 16);
}
static void stack32_give(uint32_t s) {
    pthread_mutex_lock(&g_stack32_mu);
    g_stack32_free[g_stack32_nfree++] = s;
    pthread_mutex_unlock(&g_stack32_mu);
}
static void *host_pt_tramp(void *p) {
    spawn_arg a = *(spawn_arg *)p; free(p);
    dm_thread_register_host(a.prio);
    uint32_t stk = stack32_take();
    arm32_thread_init(stk + STACK32);
    a.fn(a.arg);
    stack32_give(stk);   // the thread runs no guest code from here on
    dm_thread_exit_host();
    return NULL;
}
void *dm_guest_thread_spawn(void (*fn)(void *), void *arg, int prio, size_t stack_size) {
    spawn_arg *sa = malloc(sizeof *sa); if (!sa) die("host guest thread: allocation failed"); sa->fn = fn; sa->arg = arg; sa->prio = prio;
    host_thread *t = calloc(1, sizeof *t);                       // ThreadType is first, 0x1c0 bytes with headroom
    if (!t) die("host guest thread: allocation failed");
    if (g_is_arm32) {
        t->is_host_pt = 1;
        if (pthread_create(&t->host_pt, NULL, host_pt_tramp, sa) != 0) die("host guest thread: pthread_create failed");
        return t;
    }
    fn = spawn_tramp; arg = sa;
    stack_size = (stack_size + 0xfff) & ~(size_t)0xfff;
    // CreateThread borrows this range through MapMemory. Host malloc has no
    // guest backing/state (the audio worker failed here in Tears of the Kingdom).
    // Use SDK malloc, retaining the raw pointer until DestroyThread copies back.
#ifdef DM_X64
    t->stack_alloc = (void *)(uintptr_t)dm_x64_call1(need("malloc"), (uint64_t)(stack_size + 0xfff));
    if (!t->stack_alloc) die("host guest thread: stack allocation failed");
    void *stack = (void *)(((uintptr_t)t->stack_alloc + 0xfff) & ~(uintptr_t)0xfff);
    void *entry_guest = (void *)(uintptr_t)dm_x64_bridge_for_host("dm_spawn_tramp", (void *)fn);
    int rc = (int)dm_x64_call6(need("_ZN2nn2os12CreateThreadEPNS0_10ThreadTypeEPFvPvES3_S3_mi"),
        (uint64_t)(uintptr_t)t->tt, (uint64_t)(uintptr_t)entry_guest, (uint64_t)(uintptr_t)arg,
        (uint64_t)(uintptr_t)stack, (uint64_t)stack_size, (uint64_t)(uint32_t)prio);
    if (rc) die("host guest thread: CreateThread failed %#x", rc);
    dm_x64_call1(need("_ZN2nn2os11StartThreadEPNS0_10ThreadTypeE"), (uint64_t)(uintptr_t)t->tt);
#else
    t->stack_alloc = ((void *(*)(size_t))need("malloc"))(stack_size + 0xfff);
    if (!t->stack_alloc) die("host guest thread: stack allocation failed");
    void *stack = (void *)(((uintptr_t)t->stack_alloc + 0xfff) & ~(uintptr_t)0xfff);
    int rc = ((create_fn)need("_ZN2nn2os12CreateThreadEPNS0_10ThreadTypeEPFvPvES3_S3_mi"))(t->tt, fn, arg, stack, stack_size, prio);
    if (rc) die("host guest thread: CreateThread failed %#x", rc);
    ((tt_fn)need("_ZN2nn2os11StartThreadEPNS0_10ThreadTypeE"))(t->tt);
#endif
    return t;
}
void dm_guest_thread_join(void *tt) {
    host_thread *t = tt;
    if (t->is_host_pt) { pthread_join(t->host_pt, NULL); free(t); return; }
#ifdef DM_X64
    dm_x64_call1(need("_ZN2nn2os10WaitThreadEPNS0_10ThreadTypeE"), (uint64_t)(uintptr_t)tt);
    dm_x64_call1(need("_ZN2nn2os13DestroyThreadEPNS0_10ThreadTypeE"), (uint64_t)(uintptr_t)tt);
    dm_x64_call1(need("free"), (uint64_t)(uintptr_t)t->stack_alloc);
#else
    ((tt_fn)need("_ZN2nn2os10WaitThreadEPNS0_10ThreadTypeE"))(tt);
    ((tt_fn)need("_ZN2nn2os13DestroyThreadEPNS0_10ThreadTypeE"))(tt);
    ((void (*)(void *))need("free"))(t->stack_alloc);
#endif
    free(t);
}

static struct { int malloc_ok, lock_owned, handle; } g_st;
static void selftest_body(void *arg) {
    (void)arg;
#ifdef DM_X64
    void *p = (void *)(uintptr_t)dm_x64_call1(need("malloc"), 4096);
    if (p) { memset(p, 0x5a, 4096); dm_x64_call1(need("free"), (uint64_t)(uintptr_t)p); g_st.malloc_ok = 1; }
    uint8_t mtx[0x40] __attribute__((aligned(16))) = {0};
    dm_x64_call3(need("_ZN2nn2os15InitializeMutexEPNS0_9MutexTypeEbi"), (uint64_t)(uintptr_t)mtx, 0, 0);
    dm_x64_call1(need("_ZN2nn2os9LockMutexEPNS0_9MutexTypeE"), (uint64_t)(uintptr_t)mtx);
    g_st.lock_owned = (int)(dm_x64_call1(need("_ZN2nn2os28IsMutexLockedByCurrentThreadEPKNS0_9MutexTypeE"), (uint64_t)(uintptr_t)mtx) & 1);
    dm_x64_call1(need("_ZN2nn2os11UnlockMutexEPNS0_9MutexTypeE"), (uint64_t)(uintptr_t)mtx);
#else
    void *(*gmalloc)(size_t) = need("malloc"); void (*gfree)(void *) = need("free");
    void *p = gmalloc(4096); if (p) { memset(p, 0x5a, 4096); gfree(p); g_st.malloc_ok = 1; }
    uint8_t mtx[0x40] __attribute__((aligned(16))) = {0};           // nn::os::MutexType (0x20 bytes, with headroom)
    ((void (*)(void *, int, int))need("_ZN2nn2os15InitializeMutexEPNS0_9MutexTypeEbi"))(mtx, 0, 0);
    ((void (*)(void *))need("_ZN2nn2os9LockMutexEPNS0_9MutexTypeE"))(mtx);
    g_st.lock_owned = ((int (*)(const void *))need("_ZN2nn2os28IsMutexLockedByCurrentThreadEPKNS0_9MutexTypeE"))(mtx) & 1;
    ((void (*)(void *))need("_ZN2nn2os11UnlockMutexEPNS0_9MutexTypeE"))(mtx);
#endif
    uint32_t thr_cur_handle(void); g_st.handle = (int)thr_cur_handle();
}
static void park_body(void *arg) { (void)arg; for (;;) sleep(3600); }   // resident (=2): simulates the pre-decode thread staying alive for the whole run, occupying the handle
void dm_guest_spawn_selftest(void) {
    const char *e = getenv("DM_GUEST_SPAWN_TEST"); if (!e) return;
    if (atoi(e) == 2) { dm_guest_thread_spawn(park_body, NULL, 16, 16 << 10); LOG("host guest thread self-check: start a resident thread (later game thread handles shift up by one)"); }
    void *tt = dm_guest_thread_spawn(selftest_body, NULL, 16, 64 << 10);
    dm_guest_thread_join(tt);
    uint32_t thr_cur_handle(void); int mine = (int)thr_cur_handle();
    int ok = g_st.malloc_ok && g_st.lock_owned && g_st.handle && g_st.handle != mine;
    LOG("%shost guest thread self-check: SDK malloc/free %s; mutex owner is this thread %s; thread handle %#x (main thread %#x)", ok ? "" : "[RED] ",
        g_st.malloc_ok ? "ok" : "broken", g_st.lock_owned ? "yes" : "no", g_st.handle, mine);
}
