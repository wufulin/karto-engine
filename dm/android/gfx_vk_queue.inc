/* nvn_queue.inc holds g_sub_mu and replay_shared.inc ends each node before
 * switching queues. Keep the hot state in place between draws. A commit
 * replaces job pointers with addresses inside the owning queue, so an idle
 * queue's bindings survive both job retirement and another queue's commits. */
typedef struct vk_replay_queue {
    struct vk_replay_queue *next;
    uint64_t serial;
    __typeof__(D) draw;
    __typeof__(R) targets;
    __typeof__(S) strides;
    int conditional_skip, shadow, counting;
    uint64_t window;
    prog_t programs[6];
    tex_t textures[9];
    uint64_t pins[9];
} vk_replay_queue;

static vk_replay_queue *replay_queues, *active_replay;

static void queue_defaults(void) {
    draw_state_reset();
    memset(&R, 0, sizeof R);
    memset(&S, 0, sizeof S);
    g_rc_skip = g_sh_rt = g_q_on = 0;
    g_q_win = 0;
}

void mtl_queue_activate(uint64_t serial) {
    vk_replay_queue *old = active_replay;
    if (old && old->serial == serial) return;
    BK_LOCK();
    if (old) {
        atomic_fetch_add(&g_queue_switches, 1);
        old->draw = D; old->targets = R; old->strides = S;
        old->conditional_skip = g_rc_skip; old->shadow = g_sh_rt;
        old->counting = g_q_on; old->window = g_q_win;
    }
    vk_replay_queue *q = replay_queues;
    while (q && q->serial != serial) q = q->next;
    if (!q) {
        q = calloc(1, sizeof *q);
        if (!q) die("Vulkan queue state allocation failed");
        q->serial = serial; q->next = replay_queues; replay_queues = q;
        queue_defaults();
    } else {
        atomic_fetch_add(&g_queue_restores, 1);
        D = q->draw; R = q->targets; S = q->strides;
        g_rc_skip = q->conditional_skip; g_sh_rt = q->shadow;
        g_q_on = q->counting; g_q_win = q->window;
        g_pso_gen++;  // restoring D bypasses draw_state_op's pipeline key comparisons
    }
    active_replay = q;
    g_queue_serial = serial;
    BK_UNLOCK();
}

void mtl_queue_forget(uint64_t serial) {
    vk_replay_queue **link = &replay_queues;
    while (*link && (*link)->serial != serial) link = &(*link)->next;
    if (!*link) return;
    BK_LOCK();
    vk_replay_queue *q = *link;
    *link = q->next;
    if (q == active_replay) {
        active_replay = NULL;
        g_queue_serial = 0;
        queue_defaults();
    }
    for (int i = 0; i < 9; i++)
        if (q->pins[i] && tex_unpin_(q->pins[i])) tex_drop(q->pins[i]);
    free(q);
    BK_UNLOCK();
}

/* The completion thread can outlive the queue. Only serials travel with
 * samples-passed reports and slots, never pointers into replay_queues. */
static uint64_t queue_samples(uint64_t first, uint64_t end, uint64_t serial) {
    uint64_t sum = 0;
    if (end - first > QRES) first = end - QRES;
    for (uint64_t i = first; i < end; i++)
        if (g_qowner[i % QRES] == serial) sum += g_qres[i % QRES];
    return sum;
}

// NVN's bound state carries over to the next submission, but a job's snapshots go once it is replayed: at each commit the bound programs and render targets are copied into
// the replay's own, as nvn_mtl.m queue_program_preserve and rt_preserve_bound do, and the targets' serials stay pinned while bound. Read every source before writing: a stage
// may already point into the copies. g_bk held
static void bound_preserve(void) {
    if (!active_replay) die("Vulkan commit without an active NVN queue");
    prog_t *programs = active_replay->programs;
    tex_t *textures = active_replay->textures;
    uint64_t *pins = active_replay->pins;
    const prog_t *b[6] = {D.bst[0], D.bst[1], D.bst[2], D.bst[3], D.bst[4], D.cprog};
    int need = 0; for (int i = 0; i < 6; i++) need |= b[i] && ((uintptr_t)b[i] < (uintptr_t)programs || (uintptr_t)b[i] >= (uintptr_t)(programs + 6));
    if (need) {
        prog_t next[6]; const prog_t *from[6]; int idx[6], n = 0;
        for (int i = 0; i < 6; i++) {
            idx[i] = -1; if (!b[i]) continue;
            int k = 0; while (k < n && from[k] != b[i]) k++;
            if (k == n) { from[n] = b[i]; next[n++] = *b[i]; }
            idx[i] = k;
        }
        memcpy(programs, next, (size_t)n * sizeof *next);
        for (int i = 0; i < 5; i++) D.bst[i] = idx[i] < 0 ? NULL : &programs[idx[i]];
        D.cprog = idx[5] < 0 ? NULL : &programs[idx[5]];
    }
    if (!R.has_rt) return;
    const tex_t *src[9]; tex_t next[9]; unsigned pend = 0;
    for (int k = 0; k < 9; k++) {
        src[k] = k == 8 ? R.rt.depth : k < R.rt.n ? R.rt.color[k] : NULL;
        uint64_t ser = src[k] ? src[k]->serial : 0;
        if (ser != pins[k]) { mtl_tex_pin(ser); if (pins[k] && tex_unpin_(pins[k])) tex_drop(pins[k]); pins[k] = ser; }
        if (src[k] && src[k] != &textures[k]) { next[k] = *src[k]; pend |= 1u << k; }
    }
    for (int k = 0; k < 9; k++) if (pend >> k & 1) { textures[k] = next[k]; if (k == 8) R.rt.depth = &textures[k]; else R.rt.color[k] = &textures[k]; }
}
