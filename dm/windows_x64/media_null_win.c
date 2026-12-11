// Minimal H.264 (AVC) and AV1 video decoder stubs for dm/windows_x64 Phase W2.1.
// VP8/VP9 still decode via bundled libvpx (hle_movie.c).
// SPDX-License-Identifier: MIT
#include "hle_movie_avc.h"
#include "hle_movie_av1.h"
#include <stdlib.h>
#include <string.h>

struct mavc { int rgba; };
mavc *mavc_new(struct movie_vt_control *control) { (void)control; return (mavc *)calloc(1, sizeof(mavc)); }
void mavc_free(mavc *a) { free(a); }
void mavc_param_sets(mavc *a, const uint8_t *p, size_t n) { (void)a; (void)p; (void)n; }
void mavc_avcc(mavc *a, const uint8_t *p, size_t n) { (void)a; (void)p; (void)n; }
int mavc_decode(mavc *a, const uint8_t *p, int n, int64_t pts_us) { (void)a; (void)p; (void)n; (void)pts_us; return 0; }
int mavc_take(mavc *a, int flush, uint8_t *nv12, int w, int h, int64_t *pts_us) {
    (void)a; (void)flush; (void)nv12; (void)w; (void)h; (void)pts_us; return 0;
}
int mavc_take_picture(mavc *a, int flush, mavc_picture *out) {
    (void)a; (void)flush; (void)out; return 0;
}
int mavc_queued(const mavc *a) { (void)a; return 0; }
int mavc_ready(const mavc *a) { (void)a; return 0; }
int mavc_bt709(const mavc *a, int h) { (void)a; return h >= 720; }
void mavc_set_rgba(mavc *a) { if (a) a->rgba = 1; }
void mavc_drop(mavc *a) { (void)a; }

struct mav1 { int unused; };
mav1 *mav1_new(struct movie_vt_control *control) { (void)control; return (mav1 *)calloc(1, sizeof(mav1)); }
void mav1_free(mav1 *a) { free(a); }
void mav1_reset(mav1 *a) { (void)a; }
int mav1_decode(mav1 *a, const uint8_t *data, size_t n, int64_t ts, mav1_picture *out) {
    (void)a; (void)data; (void)n; (void)ts; (void)out; return 0;
}
int mav1_next(mav1 *a, int drain, mav1_picture *out) {
    (void)a; (void)drain; (void)out; return 0;
}
const char *mav1_backend(const mav1 *a) { (void)a; return "null"; }
int mav1_av1c(const uint8_t *obu, size_t n, uint8_t c[4], int *w, int *h) {
    (void)obu; (void)n; (void)c; (void)w; (void)h; return 0;
}
