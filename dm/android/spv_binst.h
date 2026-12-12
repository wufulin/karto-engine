// Rewrites vertex-shader loads of DMSH_C0_BASE_INSTANCE (c0 + 0x644, element 100 component 1) to add the hardware BuiltIn BaseInstance.
// Ryujinx's Maxwell translator reads NVN's driver-constant base instance from c0[0x644] (and computes InstanceId = gl_InstanceIndex - gl_BaseInstance).
// On a GPU indirect draw (vkCmdDrawIndirect / vkCmdDrawIndexedIndirect), firstInstance lives only in GPU memory: patching c0[0x644] via vkCmdCopyBuffer
// breaks the active render pass with a full memory barrier before every such draw. Adding hardware gl_BaseInstance inside the vertex shader lets c0[0x644]
// hold only the CPU-side inst_shift (0 for all indirect draws and all direct draws without divisor > 1 shift), eliminating every render-pass break and
// keeping the c0 bank memoized across varying base_instance values.
// Self-contained (no libc), like spv_cdim.h and spv_layer.h.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "spv_lit.h"

enum { SPV_BINST_EL = 100, SPV_BINST_COMP = 1 };   // DMSH_C0_BASE_INSTANCE = 0x644 = 100 * 16 + 1 * 4

// Inspects module w[n] whose c0 uniform block is at raw binding `binding`.
// sc: 2 * w[3] words of scratch (sc[0..bound-1] flags, sc[bound..2*bound-1] integer constant values).
// Returns:
//   0: module does not read c0[0x644] (neither directly nor via dynamic/unknown indexing)
//   2: module reads c0[0x644] only via scalar OpAccessChain(c0, 0, 100, 1) -> OpLoad(32-bit int/float),
//      is a single-entry Vertex shader with BuiltIn BaseInstance (32-bit int Input in entry point interface),
//      and is safe to rewrite (*out_nloads > 0, *out_bivar, *out_bit filled; sc[ptr] & 8 marks target pointers).
//   1: module may read c0[0x644] in a form not rewritten here (or non-Vertex / no BaseInstance / malformed);
//      caller must keep c0[0x644] = base_instance and use GPU copy on indirect draws.
static int spv_binst_check(const uint32_t *w, size_t n, uint32_t binding, uint32_t *sc,
                           uint32_t *out_nloads, uint32_t *out_bivar, uint32_t *out_bit) {
    if (out_nloads) *out_nloads = 0;
    if (out_bivar) *out_bivar = 0;
    if (out_bit) *out_bit = 0;
    if (n < 5 || w[0] != 0x07230203u || !w[3]) return 1;
    uint32_t bound = w[3];
    uint32_t *fl = sc, *cv = sc + bound;
    for (uint32_t i = 0; i < bound; i++) { fl[i] = 0; cv[i] = 0xffffffffu; }
    uint32_t c0_var = 0, nvar = 0, bi_var = 0, nbi = 0, bi_pt = 0;
    int ep_cnt = 0, is_vs = 0;
    size_t fn_start = n;
    for (size_t i = 5; i < n; ) {
        uint32_t len = w[i] >> 16, op = w[i] & 0xffff;
        if (!len || i + len > n) return 1;
        if (op == 54) { fn_start = i; break; }
        if (op >= 73 && op <= 75) return 1;   // OpDecorationGroup / OpGroupDecorate / OpGroupMemberDecorate
        if (op == 15 && len >= 4) {           // OpEntryPoint model func "name" interface...
            ep_cnt++;
            if (ep_cnt == 1 && w[i + 1] == 0) is_vs = 1; else is_vs = 0;
            uint32_t q = 3;
            while (q < len) {
                uint32_t c = w[i + q++];
                if (!(c & 0xffu) || !(c & 0xff00u) || !(c & 0xff0000u) || !(c & 0xff000000u)) break;
            }
            for (; q < len; q++) if (w[i + q] < bound) fl[w[i + q]] |= 0x10u;
        } else if (op == 71 && len >= 4 && w[i + 1] < bound) {   // OpDecorate
            if (w[i + 2] == 33 && w[i + 3] == binding) fl[w[i + 1]] |= 0x04u;        // Binding
            if (w[i + 2] == 11 && w[i + 3] == 4425) { bi_var = w[i + 1]; nbi++; }    // BuiltIn BaseInstance
        } else if (op == 21 && len == 4 && w[i + 1] < bound && w[i + 2] == 32) {     // OpTypeInt 32
            fl[w[i + 1]] = (fl[w[i + 1]] & ~3u) | 1u;
        } else if (op == 22 && len == 3 && w[i + 1] < bound && w[i + 2] == 32) {     // OpTypeFloat 32
            fl[w[i + 1]] = (fl[w[i + 1]] & ~3u) | 2u;
        } else if (op == 43 && len == 4 && w[i + 1] < bound && w[i + 2] < bound) {   // OpConstant (32-bit int)
            if ((fl[w[i + 1]] & 3u) == 1u && w[i + 3] != 0xffffffffu) cv[w[i + 2]] = w[i + 3];
        } else if (op == 59 && len >= 4 && w[i + 2] < bound) {                       // OpVariable
            if (fl[w[i + 2]] & 0x04u) { c0_var = w[i + 2]; nvar++; }
            if (bi_var && w[i + 2] == bi_var && w[i + 3] == 1) bi_pt = w[i + 1];     // Input
        }
        i += len;
    }
    if (!nvar) return 0;
    if (nvar > 1) return 1;
    // Check no global variable uses c0_var as initializer
    for (size_t i = 5; i < fn_start; ) {
        uint32_t len = w[i] >> 16, op = w[i] & 0xffff;
        if (op == 59 && len >= 5 && w[i + 4] == c0_var) return 1;
        i += len;
    }
    // Resolve BaseInstance element type (must be 32-bit int Input in entry point interface)
    uint32_t bi_t = 0;
    if (is_vs && nbi == 1 && bi_var && bi_pt && (fl[bi_var] & 0x10u)) {
        for (size_t i = 5; i < fn_start; ) {
            uint32_t len = w[i] >> 16, op = w[i] & 0xffff;
            if (op == 32 && len == 4 && w[i + 1] == bi_pt && w[i + 2] == 1 && w[i + 3] < bound) {
                if ((fl[w[i + 3]] & 3u) == 1u) bi_t = w[i + 3];
                break;
            }
            i += len;
        }
    }
    // Pass 1 over functions: inspect every use of c0_var and mark scalar pointers to (0, 100, 1)
    int reads = 0, can_rw = 1;
    for (size_t i = fn_start; i < n; ) {
        uint32_t len = w[i] >> 16, op = w[i] & 0xffff;
        if (!len || i + len > n) return 1;
        for (uint32_t q = 1; q < len; q++) {
            if (w[i + q] != c0_var || spv_lit(op, q)) continue;
            if ((op == 65 || op == 66) && q == 3 && len >= 6) {   // OpAccessChain type result base member el [comp]
                uint32_t m = w[i + 4] < bound ? cv[w[i + 4]] : 0xffffffffu;
                uint32_t el = w[i + 5] < bound ? cv[w[i + 5]] : 0xffffffffu;
                if (m != 0 || el == 0xffffffffu) { reads = 1; can_rw = 0; continue; }
                if (el != SPV_BINST_EL) continue;
                if (len == 7 && w[i + 6] < bound && cv[w[i + 6]] != 0xffffffffu) {
                    if (cv[w[i + 6]] != SPV_BINST_COMP) continue;   // .x (0x640 point size), .z, .w: untouched
                    reads = 1;
                    if (w[i + 2] < bound) fl[w[i + 2]] |= 0x08u; else can_rw = 0;
                } else {
                    reads = 1; can_rw = 0;   // whole vec4[100] or dynamic component
                }
            } else {
                reads = 1; can_rw = 0;
            }
        }
        i += len;
    }
    if (!reads) return 0;
    if (!can_rw || !bi_t) return 1;
    // Pass 2 over functions: verify every use of marked pointers is a 32-bit scalar OpLoad
    uint32_t nloads = 0;
    for (size_t i = fn_start; i < n; ) {
        uint32_t len = w[i] >> 16, op = w[i] & 0xffff;
        for (uint32_t q = 1; q < len; q++) {
            uint32_t id = w[i + q];
            if (id >= bound || !(fl[id] & 0x08u) || spv_lit(op, q)) continue;
            if ((op == 65 || op == 66) && q == 2) continue;   // pointer's own definition
            if (op == 61 && q == 3 && len >= 4 && w[i + 1] < bound && (fl[w[i + 1]] & 3u)) {
                nloads++;
                continue;
            }
            return 1;
        }
        i += len;
    }
    if (!nloads) return 0;
    if (out_nloads) *out_nloads = nloads;
    if (out_bivar) *out_bivar = bi_var;
    if (out_bit) *out_bit = bi_t;
    return 2;
}

// Rewrites w[n] into out[cap] when spv_binst_check returns 2: replaces each OpLoad of c0[0x644] with
// (gl_BaseInstance + c0[0x644]) preserving the original load result type and SSA ID.
// *out_rc receives spv_binst_check's return value (0/1/2). *need receives required output words (0 if rc != 2).
// Returns written word count, or 0 if not rewritten or out == NULL / cap < *need.
static size_t spv_binst_rewrite(const uint32_t *w, size_t n, uint32_t binding, uint32_t *sc,
                                uint32_t *out, size_t cap, size_t *need, int *out_rc) {
    if (need) *need = 0;
    uint32_t nloads = 0, bi_var = 0, bi_t = 0;
    int rc = spv_binst_check(w, n, binding, sc, &nloads, &bi_var, &bi_t);
    if (out_rc) *out_rc = rc;
    if (rc != 2) return 0;
    size_t want = n + 17u * (size_t)nloads;
    if (need) *need = want;
    if (!out || cap < want) return 0;
    uint32_t bound = w[3], nid = bound, *fl = sc;
    size_t k = 0;
    for (; k < 5; k++) out[k] = w[k];
    int fn = 0;
    for (size_t i = 5; i < n; ) {
        uint32_t len = w[i] >> 16, op = w[i] & 0xffff;
        if (op == 54) fn = 1;
        if (fn && op == 61 && len >= 4 && w[i + 3] < bound && (fl[w[i + 3]] & 0x08u)) {
            uint32_t lt = w[i + 1], orig = w[i + 2], uv = nid++;
            for (uint32_t q = 0; q < len; q++) out[k + q] = w[i + q];
            out[k + 2] = uv;
            k += len;
            if (lt == bi_t) {
                uint32_t hw = nid++;
                out[k++] = 4u << 16 | 61u; out[k++] = bi_t; out[k++] = hw; out[k++] = bi_var;
                out[k++] = 5u << 16 | 128u; out[k++] = bi_t; out[k++] = orig; out[k++] = hw; out[k++] = uv;
            } else {
                uint32_t ui = nid++, hw = nid++, sm = nid++;
                out[k++] = 4u << 16 | 124u; out[k++] = bi_t; out[k++] = ui; out[k++] = uv;
                out[k++] = 4u << 16 | 61u; out[k++] = bi_t; out[k++] = hw; out[k++] = bi_var;
                out[k++] = 5u << 16 | 128u; out[k++] = bi_t; out[k++] = sm; out[k++] = hw; out[k++] = ui;
                out[k++] = 4u << 16 | 124u; out[k++] = lt; out[k++] = orig; out[k++] = sm;
            }
            i += len;
            continue;
        }
        for (uint32_t q = 0; q < len; q++) out[k + q] = w[i + q];
        k += len;
        i += len;
    }
    out[3] = nid;
    return k;
}
