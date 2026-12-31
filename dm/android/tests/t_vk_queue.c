/* CPU-only harness for the Vulkan queue hooks. No device or guest data required. */
#include <assert.h>
#include <stdint.h>
#include <stdatomic.h>
static _Atomic uint64_t g_queue_switches, g_queue_restores;
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
typedef struct { uint64_t serial; } prog_t, tex_t;
static struct { const prog_t *bst[5], *cprog; int mask; } D;
static struct { struct { int n; const tex_t *color[8], *depth; } rt; int has_rt, has_sc; } R;
static struct { int64_t row, img; } S;
static int g_rc_skip, g_sh_rt, g_q_on, refs[8], drops[8];
static uint64_t g_pso_gen, g_q_win, g_queue_serial;
static void draw_state_reset(void) { memset(&D, 0, sizeof D); D.mask = 255; g_pso_gen++; }
static void mtl_tex_pin(uint64_t s) { if (s) refs[s]++; }
static int tex_unpin_(uint64_t s) { assert(s && refs[s]); return !--refs[s]; }
static void tex_drop(uint64_t s) { drops[s]++; }
enum { QRES = 4 };
static uint64_t g_qowner[QRES] = {1, 2, 1, 2}, g_qres[QRES] = {2, 7, 3, 9};
#define die(msg) abort()
#define BK_LOCK() ((void)0)
#define BK_UNLOCK() ((void)0)
#include "gfx_vk_queue.inc"

int main(void) {
    assert(queue_samples(0, 4, 1) == 5 && queue_samples(0, 4, 2) == 16);
    assert(queue_samples(0, 6, 1) == 5 && queue_samples(3, 5, 1) == 2);
    prog_t p = {11};
    tex_t t = {1}, z = {2};
    mtl_queue_activate(1);
    D.bst[0] = D.cprog = &p;
    D.mask = 7;
    R.has_rt = R.has_sc = R.rt.n = 1;
    R.rt.color[0] = &t; R.rt.depth = &z;
    S.row = 64; S.img = 512;
    g_rc_skip = g_sh_rt = g_q_on = 1; g_q_win = 19;
    bound_preserve();
    uint64_t gen = g_pso_gen;
    mtl_queue_activate(1);
    assert(g_queue_serial == 1 && g_pso_gen == gen && refs[1] == 1);
    mtl_queue_activate(2);
    assert(!D.bst[0] && !D.cprog && !R.has_rt && !R.has_sc);
    assert(!S.row && !S.img && !g_rc_skip && !g_sh_rt && !g_q_on && !g_q_win);
    assert(D.mask == 255 && g_pso_gen != gen);
    p.serial = 22; D.bst[0] = &p;
    R.has_rt = R.rt.n = 1; R.rt.color[0] = &t;
    bound_preserve();
    assert(refs[1] == 2 && refs[2] == 1);
    t.serial = 3; z.serial = 4;
    gen = g_pso_gen;
    mtl_queue_activate(1);
    assert(g_pso_gen != gen && D.mask == 7 && D.cprog == D.bst[0] && D.cprog->serial == 11);
    assert(R.has_sc && R.rt.color[0]->serial == 1 && R.rt.depth->serial == 2);
    assert(S.row == 64 && S.img == 512 && g_rc_skip && g_sh_rt && g_q_on && g_q_win == 19);
    assert(g_queue_switches == 2 && g_queue_restores == 1);
    for (int i = 0; i < 10000; i++) {
        mtl_queue_activate(2);
        assert(D.bst[0]->serial == 22 && !D.cprog && R.rt.color[0]->serial == 1);
        bound_preserve();
        mtl_queue_activate(1);
        assert(D.cprog->serial == 11 && R.rt.depth->serial == 2);
        bound_preserve();
    }
    assert(refs[1] == 2 && refs[2] == 1);
    mtl_queue_forget(2); mtl_queue_forget(2);
    assert(refs[1] == 1 && !drops[1] && D.cprog->serial == 11);
    mtl_queue_forget(1);
    assert(!g_queue_serial && !refs[1] && !refs[2] && drops[1] == 1 && drops[2] == 1);
    mtl_queue_activate(1);
    assert(!D.cprog && !R.has_rt && !g_rc_skip);
    mtl_queue_forget(1);
    puts("Vulkan queue state and lifetime OK");
}
