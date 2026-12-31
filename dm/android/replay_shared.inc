// Non-Metal backends submit each node independently and resolve bindings at replay.
// Metal's submission snapshots and its buffer-length caches are not used here.
int mtl_sb_snap_on(void) { return 0; }
void mtl_cs_sb_masks(uint64_t serial, uint32_t *ro, uint32_t *wr) { *ro = 0; *wr = UINT32_MAX; }
mtl_sbq *mtl_sbq_begin(void) { return NULL; }
void mtl_sbq_take(mtl_sbq *t, uint64_t addr, uint64_t size) {}
void mtl_sbq_seal(mtl_sbq *t) {}
void mtl_sbq_set(mtl_sbq *t) {}
void mtl_sbq_release(mtl_sbq *t, uint64_t fence) {}
int mtl_sub_can_coalesce(int has_write) { return 0; }
void mtl_sub_coalesce_step(int sync_barrier, int ub_changed, int queue_switch) {}
uint64_t mtl_reg_gen_now(void) { return 0; }
void mtl_sub_set_reg_gen(uint64_t rg) {}
void mtl_pool_shcode(uint64_t addr) {}
void mtl_vbuf_add(const void *buf, const void *pool, const void *mem, uint64_t size) {}
void mtl_vbuf_del(const void *buf) {}
void mtl_vbuf_drop_pool(const void *pool) {}
void mtl_vbuf_drop_range(const void *mem, uint64_t size) {}
void mtl_bbuf_add(const void *buf, const void *pool, const void *mem, uint64_t size) {}
void mtl_bbuf_del(const void *buf) {}
void mtl_bbuf_drop_pool(const void *pool) {}
void mtl_vtex_drop_pool(const void *pool) {}
void mtl_vtouch_add(const void *mem, uint64_t size) {}
int mtl_tex_cpu_flushed(const tex_t *t) { return mtl_tex_cpu_rewritten(t); }
// No CADisplayLink or outstanding Metal presentation tickets on these hosts.
int mtl_link_screen_slow(int rate) { return 0; }
int mtl_link_silent(void) { return 1; }
int mtl_present_wait_timeout(uint64_t ticket, uint64_t timeout_ns) { return 1; }
