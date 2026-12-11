// Frame step in whole vsyncs (pure function, shared by Mac / iOS; unit test tests/t_fstep.c). The rewriter's frame-step stubs (patch_nso.py FRAME_STEP: Tears of the Kingdom 1.4.3,
// Breath of the Wild 1.9.0) step the game by the vsyncs (1/60 s) the host hands them each frame, and the host keeps each frame on screen for k vsyncs (hle_nvn.c present_itv).
// At a steady rate the step is the time on screen: even motion, and only steps the games' own interval logic uses (60 / 30 / 20 fps). Real time the game falls behind (a late
// frame, a hitch) is a debt paid back one extra vsync per frame, so over time game time = real time. k follows the frames' cost: three late frames in a row step up to the cost
// (30 fps when 60 does not hold: no 40 fps steps on 120 Hz screens) when the frames at k also fall short of it on average (FSTEP_LATE over the last FSTEP_RUN frames); 30 frames
// in a row on time whose cost, or the mean cost of the hold's frames, would fit k − 1 try it, and a trial that fails waits twice as long before the next (1 s → 8 s), so a device on the edge does not flap.
// A trial that held is judged by its run as a probe is: a step up before the run lasts FSTEP_HOLD_MAX counts as a failed trial (an edge scene that steps up again within
// seconds went back and forth every few seconds with a trial wait of 1 s each time).
// The average: a frame late by FSTEP_LATE is the rate of a hold that does not hold (53 fps is not 60), but three such frames in a row among frames on time are not. Frames whose
// cost scatters around k (Mario Kart World on an M4 Max: 20–30% of them 1–5 ms late, 57.5–61 fps and game time 0.99–1.02 of real time with no holds) met three in a row about once
// a second and spent half the time at 30 or 20, up and down 30 times a session (issue #1823); a short hitch (pipeline compiles) stepped to 30 the same way. The late frames are
// paid back by the step, so only a rate that falls short of k is worth a longer hold. Where the step cannot pay them back (120 fps, where the game steps by its target: a late
// frame is slow motion) three late frames still raise the hold. The step goes to the cheapest of the three late frames' cost: a hitch as the third no longer meant 20 fps.
// The average leaves out the window's longest frame: a lone stall (43-68 ms of texture streaming or a pipeline built in play) among those near-misses filled two thirds of
// the limit and stepped to 30 for a second: four of the five rises in a few races (issue #1823, after the fix above). Two stalls in 30 frames still count one.
// A game takes steps up to its stub's largest (smax; Mario Kart World's interval logic stops at 2): k and the paid-back step stay within it, or the frames held longer than the
// game steps play in slow motion and the debt counted as paid is lost.
// A probe is a trial back to kmin that the cost does not justify: while the caller reports the CPU slowed for reasons other than heat (an iPhone's performance controller
// parks a game that waits out a long hold on the efficiency cores at half the clock, where its cost never fits k − 1 again), the hold-off alone starts one. Its first
// FSTEP_GRACE frames may be late without failing it, the time the controller needs to raise the clock for the shorter deadline; after them it is judged like a trial.
// A probe that holds leaves the hold-off as it is, and the run at kmin it starts must last FSTEP_HOLD_MAX (8 s) before the hold-off returns to 1 s: a shorter one counts as
// a failed probe, so a CPU that really cannot hold kmin is not probed every second.
// A step up after a run at kmin of FSTEP_HOLD_MAX keeps the cost that held there, and a cost at the longer hold of at most FSTEP_SAME times it starts a probe too: the scene
// costs what it did, so the step up came from a hitch (Breath of the Wild on an iPhone: pipeline compiles after a cutscene). The fit trial alone does not bring such a game
// back: an iPhone lowers its GPU clock until the work fills most of the frame, so a GPU-bound game's cost sits near FSTEP_FIT at either hold (BotW: GPU 12.8–15.2 ms at hold
// 2, p50, where hold 1 had held for minutes; the same 4,900 draws took 5.8 ms after a trip to the background and 13.5 ms half a minute later).
// A cap that falls and rises again (a movie, hle_movie.c dm_movie_hz; the iOS thermal cap in hle_nvn.c) keeps what was learned at each kmin: the cost that held it
// (cref) and the GPU reference (nvn_fgpu below); and the frames after the cap rises are a probe with its grace, as the clocks are still set for the longer hold. Before, the
// rise set k to kmin with no grace, so three frames late while the clock rose stepped up again, with cref dropped at the cap change and a GPU reference taken at the 30 fps
// cap: neither the fit trial (a GPU-bound cost near FSTEP_FIT) nor a probe brought kmin back (t_fstep: the movie and thermal cap cases). A cref kept from before the cap
// starts a probe only when the cost at the longer hold is within FSTEP_SAME of it, and a failed probe doubles the hold-off as any other does.
// A hold above kmin that the frames held, on time, for FSTEP_RUN frames keeps their cost (kheld): from a longer hold, a trial back to it starts after the hold-off when that
// cost fits it, whatever the cost at the longer hold is, with a probe's grace for the clock to rise. A GPU's clock falls until the work fills the longer hold: Ocarina of Time on
// the Odin 3 took 20-22 ms a frame at hold 2, then 26-31 ms at hold 3 after one heavy moment stepped it there, a cost at FSTEP_FIT of hold 2 that never made the fit trial's run of
// 30, so it stayed at 20 fps (the probe goes to kmin, 60 fps, which does not hold there). Three such trials failing in a row forget the cost until the frames hold that hold again
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

#define FSTEP_MAX 3           // the largest step: both games' own interval logic uses 1–3 (BotW clamps to [2, 3], TOTK picks 2 or 3), so their integer readers never see 4
#define FSTEP_LATE 0.1        // a frame is late when it or its GPU work took this many vsyncs (1.7 ms) more than k: 53 fps is not 60 (start-to-start jitter on time is well below)
#define FSTEP_SHORT_MAX 2.0  // a frame counts at most this many vsyncs past its hold toward the average (a load's stall is one long frame, not a rate)
#define FSTEP_FIT 0.95        // a frame would fit k − 1 when its cost is at most this share of it. Hold 1 keeps frames of up to about 1.03 vsyncs (three late in a row and
                              // a mean past FSTEP_LATE step up), so a fit of 0.85 left 0.85–1.0 between the two: where the GPU clock barely follows the hold (Ocarina of
                              // Time on a base M5 and an M4 Pro, 15 ms at either hold) a scene there stayed at 30 for good after anything stepped it up (issue #2400)
#define FSTEP_RUN 30          // frames in a row that fit k − 1 before a trial, and frames a trial must hold
#define FSTEP_MISS 3          // frames of such a run that fit k but not k − 1 (not late): more end the run. A scene's odd heavier frame (OoT on the Odin 3 at hold 3: 1.86 vsyncs
                              // every dozen frames of 1.2) ended every run, and a trial back to hold 2 waited over 700 frames
#define FSTEP_SETTLE 4        // a trial's first frames, whose lateness neither fails it nor counts: presents queued at the longer hold still come at its pace (the Odin 3: the first
                              // three frames of every trial from hold 3 to 2 showed 3 vsyncs at a GPU time of 1.2, and failed it)
#define FSTEP_DEBT_MAX 15.0   // debt kept at most (0.25 s): the rest of a long stall (a load) is dropped, not replayed
#define FSTEP_HOLD0 60.0      // vsyncs since the last step up before a trial: 1 s, doubled after each failed trial up to 8 s
#define FSTEP_HOLD_MAX 480.0
#define FSTEP_GRACE 30        // a probe's first frames, whose lateness neither fails it nor counts toward a step up (the controller lowered the clock within 10 frames of a step to 30)
#define FSTEP_NEAR_FIT 1.0    // probe_near's headroom rule for a probe to a hold above kmin: the GPU's best time there against the hold itself, not FSTEP_FIT of it. A governor
                              // that sizes the clock to about 75 % busy leaves Ocarina of Time at hold 3 at 2.25-2.4 vsyncs, past FSTEP_FIT's 2.26, so no probe to hold 2 was made
                              // (Saria's scene on a Galaxy S25 Edge: 20 fps for 15 minutes at 389 of 1,200 MHz); a probe that fails there still shows its frames sooner than hold 3
#define FSTEP_SAME 1.1        // the cost at the longer hold against the cost that held kmin: at most this much is the same scene (BotW at hold 2: 1.0–1.07 times its hold-1 GPU time)
// The grace is renewed (nvn_fstep.ramp) while the probe's frames keep getting cheaper: a controller that raises the clock slowly is still raising it. macOS raises the GPU clock
// of a game that misses its deadline at 85–100% GPU occupancy by about 100 MHz a second (Breath of the Wild on an M5 Pro: 338 → 432 MHz over a 33-frame probe, GPU 24.8 → 18.5 ms,
// then the probe failed at 22 ms frames; hold 1 needs about 560 MHz there), where the iPhone's controller settles within the 30 frames. A window of FSTEP_GRACE frames whose
// second half cost at most 1 − FSTEP_RAMP of its first half, and had a late frame (a window on time is judged as a trial), starts another, up to FSTEP_PROBE_MAX frames in all
#define FSTEP_RAMP 0.05       // the fall in cost from one half of a grace window to the next that shows the clock still rising (the per-frame noise of a 25 ms frame is 4%, of 15 frames 1%)
#define FSTEP_PROBE_MAX 180   // grace frames a probe may take in all (3 s at 60 fps): a clock that keeps rising without reaching the hold is not waited for longer
// A frame late at a hold its GPU fits with room (gpu at most FSTEP_FIT × k) by at most FSTEP_LATE_SOFT vsyncs is the replay pipeline's lateness, not the scene's: the chunks'
// turnover and the game's own waits add a few ms over the GPU's time, and a longer hold would only pace the GPU slower (the clock governors follow the hold). Such frames
// are late for the debt (paid back) but do not step up. And from a longer hold, when the GPU's time has fitted k − 1 for FSTEP_RUN frames, k − 1 is tried with a probe's
// grace whatever the cost at k says (the cost at k holds the longer hold's own waits): Ocarina of Time on a OnePlus Pad 3 at hold 3 measured 2.15 vsyncs of cost with
// 1.3 of GPU, and at hold 2 its frames were 2.0–2.1 (27.5 fps, 32 ms of GPU-bound pipeline); the fit trial (cost ≤ 1.7) and the probe (to hold 1) never tried 2. Three such
// trials failing in a row stop them until the hold changes
#define FSTEP_LATE_SOFT 0.5   // 8 ms at 60 Hz: a frame later than that at a hold its GPU fits steps up as before (the debt pays the rest back). Ocarina of Time's Kokiri frames at hold 2 on the Pad 3 are 2.0–2.4 vsyncs with a p95 of 2.65; at 0.3 three of 2.32–2.39 in a row stepped up after 22 s
#define FSTEP_GFIT_MISS 10    // late frames a GPU-fit run of FSTEP_RUN may hold: at hold 3 one frame in ten is late there (the hold's own pacing), and FSTEP_MISS (3) ended every run
// A trial back to a hold the frames held earlier in the scene (kheld: FSTEP_RUN frames on time there), whichever rule started it (the kheld trial, the GPU-fit trial, a probe
// to the next hold), gets tgrace frames of grace instead of FSTEP_GRACE when the caller sets it: a phone's GPU governor sizes the clock to the busy share, so at the longer
// hold it keeps a clock at which the GPU does not fit the shorter one, and only a trial that lasts long enough for it to see the GPU busy raises it again. Ocarina of Time on
// a Galaxy Z Fold 8 held hold 2 (GPU 1.6 vsyncs at 826 MHz) until a heavy moment sent it to 3, where the clock fell to 578 MHz and the GPU took 2.2; for six minutes every trial
// back to 2 failed within 30-45 frames with the GPU still at 2.1-2.3 (39 failed trials), and one that met the clock already up held 2 to the end of the run. The long grace ends
// early once FSTEP_TBAD frames in a row run later than a frame at the longer hold would (shown or cost more than k + 1 vsyncs: a stutter past what the longer hold shows), or
// once its frames have added half of FSTEP_DEBT_MAX to the debt, counting what was dropped (past that it would be dropped, the game slowed, not paid back). What is left is
// then the ordinary grace, counted from the trial's start: a trial with the long grace is never judged sooner than one without. Tears of the Kingdom on a Galaxy S25 Edge with
// the GPU clock held up: right after a load, the trials back to hold 2 ended at their first frame, as the debt at hold 3 (no payback there) was past 7.5 vsyncs, and failed
// while the area streamed in (frames of 2.8-3.5 vsyncs), where main's 30-frame grace held. Three such trials to one hold failing in a row stop the long grace there until the
// frames hold that hold again, a trial to it holds, or FSTEP_TCOOL has passed since the last failure; then one more is made, and its failure stops it for FSTEP_TCOOL again.
// Without the time limit the stop kept hold 3 for the whole of two of three launches (20 fps, the GPU at 1,200 MHz and 4.5-11 ms a frame: no other rule would try hold 2 there,
// as the top-clock trials had counted as GPU-fit ones and stopped those too). Trials to kmin keep FSTEP_GRACE (kheld is not learned there)
// A hold the scene never held gets the long grace too when the caller sets tnew and the GPU would fit it at its top clock: gpu_top, the frame's GPU time scaled by the clock
// (GPU time x current MHz / top MHz, from the caller; 0 where the clock is not readable), averaged at the current hold (gtop), at most FSTEP_FIT of the hold. Without a clock
// the cost of the frames on time at the current hold (ccur) stands in, which at a governor's low clock rarely fits. Where the clock is read, a held hold needs that fit too:
// under a thermal cap the top clock allowed falls, and a Galaxy S25 Edge capped at 660-734 MHz, where hold 2 never fits, took 48 long trials in 15 minutes (each held hold 2
// for a few hundred frames once in a while, which ended the three-failure stop). And such a fit, FSTEP_RUN frames in a row, starts a trial
// itself (no other rule would: no cost that held, no GPU fit at the current clock, no reference at kmin for a probe): Ocarina of Time on a Galaxy Z Fold 8, GPU 2.2 vsyncs at hold
// 3 at 578 MHz, 1.2 at its top clock. The three-failure stop and the early ends hold for these as for the others; they are not GPU-fit trials (gfail)
#define FSTEP_TGRACE 180      // the long grace (the caller's default; hle_nvn.c DM_FSTEP_TRIAL_GRACE): 6 s at hold 2 when every frame shows 2 vsyncs, 9 s when every one shows 3
#define FSTEP_TBAD 3          // frames in a row later than the longer hold would show them, which end the long grace
#define FSTEP_TCOOL 2700.0    // vsyncs (45 s) after the last failed long trial to a hold before its three-failure stop lifts for one more trial

typedef struct {
    int k, step;              // vsyncs each frame stays on screen; the step handed to the game for the next frame (k, or k + 1 while paying back)
    int kmin;                 // the last call's kmin (a lower one takes effect at once)
    double debt;              // real time the game is behind, in vsyncs
    int late_run, fit_run, trial;   // late frames in a row; frames in a row whose cost fits k − 1; frames left of a trial at k − 1 (0 = none)
    int probe, grace;         // 1: the trial in progress is a probe; 2: a probe held and its run at kmin has not ended yet; frames left of the probe's grace
    int ramp;                 // set by the caller (kept): 1 = a probe's grace is renewed while its frames keep getting cheaper (FSTEP_RAMP; the host's DM_FSTEP_PROBE_RAMP)
    int near_fit_off;         // set by the caller (kept): 1 = probe_near's headroom for a probe above kmin is FSTEP_FIT of the hold, as before FSTEP_NEAR_FIT (hle_nvn.c DM_FSTEP_NEAR_JUDGE=0)
    int probe_near;           // set by the caller (kept): 1 = a probe from a hold two or more above kmin goes to the next shorter hold, not to kmin. A phone's GPU governor sizes the clock
                              // to the busy share, so a probe only has to make the frames late at the next hold for the clock to rise; at kmin (60 fps) a 30 fps game's frames are
                              // late whatever the clock, the probe fails, and the step up lands on the cost's hold, where the clock falls again (Ocarina of Time on a Galaxy S25 Edge)
    double pa, pb; int plate, ptotal;   // the current grace window: the cost of its first and second halves (sums), its late frames; grace frames this probe has taken in all
    double hold, since;       // vsyncs a trial waits for after a step up; vsyncs since the last step up
    int tpend; double tsince; // a trial that held and whose run at its hold has not lasted FSTEP_HOLD_MAX yet (a step up before then fails it), and vsyncs since it held
    int per_vsync;            // set by the caller: the ticks a 1/60 s vsync is (0 = 1). At 120 fps the unit is 1/120 s (hle_nvn.c fps_high), and the waits between trials stay the same real time
    double shown_slack;       // vsyncs a frame on time may show longer than k (set by the caller): one refresh on screens whose rate is not a multiple of 60; the cost keeps FSTEP_LATE
    int screen;               // set by the caller before each call, then cleared: 0 = judge lateness by shown and cost; 1 = the screen showed a recent frame on time, 2 = late. With present
                              // snapshots (nvn_mtl.m) the game runs ahead of the screen and a frame that runs long is absorbed, so only what the screen shows counts
    double run, crun, cref;   // vsyncs at kmin in a row; the cost of its frames on time (running mean; not during a probe's trial, whose frames run while the clock rises);
                              // crun when the last run of FSTEP_HOLD_MAX or more ended in a step up or a cap change (0 = none yet)
    double ccur; int ck, cn;  // the cost of the frames on time at the longer hold ck (running mean) and their count
    int ckmin;                // the kmin run, crun and cref belong to
    double cref_at[FSTEP_MAX + 1];   // cref of each kmin, kept while another kmin is in force
    double kheld[FSTEP_MAX + 1];     // the cost of the frames on time at each hold above kmin, once FSTEP_RUN of them held it (0 = none or forgotten)
    int mtrial, mfail;        // the trial in progress is one by kheld; such trials failed in a row
    double gpu;               // set by the caller before each call: the frame's GPU time in vsyncs (0 = not known), for the soft-late rule and the GPU-fit trial
    int gfit_run, gfit_miss, gtrial, gfail;   // frames whose GPU time fits k − 1 (a run; late frames in it, at most FSTEP_GFIT_MISS); the trial in progress is one by the GPU fit; such trials failed in a row
    int fit_miss, settle;     // frames of the current fit run that fit k but not k − 1; frames left of a trial's settling (FSTEP_SETTLE)
    int tgrace;               // set by the caller (kept): the long grace of a trial back to a hold that held, in frames (0 = off: FSTEP_GRACE as for any trial)
    int tg, tgt, tbad;        // the grace in progress is the long one; the trial in progress had it; frames in a row later than the longer hold (FSTEP_TBAD)
    int tgfail[FSTEP_MAX + 1];   // trials with the long grace to each hold that failed in a row (3 stop it there, for FSTEP_TCOOL after the last)
    double tfail_at[FSTEP_MAX + 1], now, tdebt;   // when the last of them failed; vsyncs since the first call; debt + dropped when the long grace in progress started
    int ttrial;               // the trial in progress was started by the top-clock fit
    uint64_t tgtrials, tgends, tlifts;   // statistics: trials given the long grace; long graces ended early; three-failure stops lifted after FSTEP_TCOOL
    int tnew;                 // set by the caller (kept): a hold the scene never held gets the long grace when the GPU would fit it at its top clock (and such a fit starts a trial)
    double gpu_top;           // set by the caller before each call: the frame's GPU time scaled to the GPU's top clock, in vsyncs (0 = the clock is not known)
    double gtop; int gtn, gtk, gtop_run;   // gpu_top averaged at the current hold gtk over gtn frames; frames in a row whose average fits k − 1
    uint64_t tnewtrials;      // statistics: trials started by the top-clock fit
    double over[FSTEP_RUN], over_sum; int over_i, over_k;   // the last FSTEP_RUN frames at the hold over_k: shown − k of each (clamped), their sum; the next slot
    double last_cost[3];      // the last three frames' costs, oldest first
    int smax;                 // set by the caller: the largest step the game takes (its stub's STEP_MAX; 0 = FSTEP_MAX)
    int no_payback;           // set by the caller: 1 = the game does not take the step (120 fps: it steps by its target), so three late frames raise the hold whatever the average
    uint64_t late, paid, ups, downs, failed, probes; double dropped;   // statistics for the log
} nvn_fstep;

// A drain of frames standing in the display link's queue in a frame's time (hle_nvn.c fstep_tick, g_fs_drain; nvn_link_drain.h): the acquire waited extra link ticks while the
// screen showed every queued frame for its hold, so the part that made the frame longer than its hold is neither a late frame nor time the game owes: it comes out of the
// frame's time. (The wait for the screen without the link is not one: there a frame longer than its hold is one the screen showed late.) span: time since the previous frame's
// start; hold: the hold the frame had; first: drain in the acquire that started this frame, part of *pacing (its pacing wait); before: drain in later acquires of the previous
// frame, in span but not in *pacing. Returns span less the cut; *pacing loses the cut's part in it (the frame's CPU time, span − pacing, keeps what it was, less the later
// acquires' wait, which was no work either). All in the same unit (ns).
static inline uint64_t nvn_fstep_drain_cut(uint64_t span, uint64_t hold, uint64_t first, uint64_t before, uint64_t *pacing) {
    if (first > *pacing) first = *pacing;
    uint64_t over = span > hold ? span - hold : 0, cut = first + before < over ? first + before : over;
    *pacing -= cut < first ? cut : first;
    return span - cut;
}

// Whether the cost at the longer hold is the cost that held kmin (a probe without a slowed report)
static inline int nvn_fstep_same(const nvn_fstep *s) { return s->cref > 0 && s->cn >= FSTEP_RUN && s->ccur <= FSTEP_SAME * s->cref; }
// Whether hold to would fit the GPU at its top clock (tnew): the clock-scaled GPU time at the current hold, or without a clock the cost of its frames on time
static inline int nvn_fstep_topfit(const nvn_fstep *s, int to) {
    double v = s->gtn >= 8 && s->gtop > 0 ? s->gtop : s->cn >= FSTEP_RUN ? s->ccur : 0;
    return v > 0 && v <= FSTEP_FIT * to;
}
// Whether the long grace is stopped at hold to: three of its trials there failed in a row, the last less than FSTEP_TCOOL ago. Once that has passed, one more is allowed
static inline int nvn_fstep_tstop(nvn_fstep *s, int to) {
    if (s->tgfail[to] < 3) return 0;
    if (s->now - s->tfail_at[to] < FSTEP_TCOOL * (s->per_vsync ? s->per_vsync : 1)) return 1;
    s->tgfail[to] = 2; s->tlifts++; return 0;
}
// The grace of a trial to hold to that starts now: the long one when the frames held that hold earlier, or (tnew) it would fit the GPU at its top clock, above kmin, and the
// long ones there are not stopped (nvn_fstep_tstop)
static inline int nvn_fstep_tgrace(nvn_fstep *s, int to, int kmin) {
    s->tbad = 0;
    int clock = s->gtn >= 8 && s->gtop > 0;   // the clock is read: a hold that does not fit even at the top clock allowed now (a thermal cap) gets no long grace, held or not
    s->tg = s->tgt = s->tgrace > 0 && to > kmin && to <= FSTEP_MAX && (s->kheld[to] > 0 || (s->tnew && nvn_fstep_topfit(s, to))) && (!clock || nvn_fstep_topfit(s, to)) && !nvn_fstep_tstop(s, to);
    if (!s->tg) return FSTEP_GRACE;
    s->tdebt = s->debt + s->dropped; s->tgtrials++; return s->tgrace > FSTEP_GRACE ? s->tgrace : FSTEP_GRACE;
}

// Once per frame. shown: real time since the previous frame's start, in vsyncs; cost: the frame's work, max(CPU, GPU), in vsyncs (a GPU that cannot keep up makes frames late too); kmin: 1 at a 60 fps cap, 2 at 30;
// kmax: the longest hold (FSTEP_MAX; 2 at a 30 fps cap, where the display link runs at 30 Hz and holds only even counts); fixed: a step the game has set itself (BotW's
// VFR override; 0 = none), which the host then holds as it is; slow: the CPU runs below its speed for reasons other than heat, so a cost above k − 1 is no evidence
// against kmin (probes). Returns the step for the next frame; s->k is how long that frame stays on screen
static inline int nvn_fstep_next(nvn_fstep *s, double shown, double cost, int kmin, int kmax, int fixed, int slow) {
    const double hold0 = FSTEP_HOLD0 * (s->per_vsync ? s->per_vsync : 1), hold_max = FSTEP_HOLD_MAX * (s->per_vsync ? s->per_vsync : 1);
    if (kmin < 1) kmin = 1;
    const int smax = s->smax > 0 && s->smax < FSTEP_MAX ? s->smax : FSTEP_MAX;
    if (kmax > smax) kmax = smax;
    if (kmin > smax) kmin = smax;
    if (kmax < kmin) kmax = kmin;
    if (!s->hold) s->hold = hold0;
    if (fixed > 0) {   // the game's own step: speed is right by construction, nothing to pay back
        s->k = s->step = fixed < smax ? fixed : smax;
        s->debt = 0; s->late_run = s->fit_run = s->trial = s->probe = s->grace = s->tpend = 0; s->run = 0; s->tg = s->tgt = s->ttrial = 0;
        s->kmin = FSTEP_MAX + 1;   // when it ends, k starts again from kmin
        return s->step;
    }
    if (!s->k) { s->k = s->step = s->kmin = kmin; return s->step; }   // first frame: nothing measured yet
    int held = s->k;   // the frame that just ended stayed on screen this long
    if (held != s->over_k) { s->over_k = held; s->over_sum = 0; s->over_i = 0; memset(s->over, 0, sizeof s->over); }   // judged against the hold in force, not the frames before a step
    double over = shown - held; if (over < -1) over = -1; if (over > FSTEP_SHORT_MAX) over = FSTEP_SHORT_MAX;
    s->over_sum += over - s->over[s->over_i]; s->over[s->over_i] = over; s->over_i = (s->over_i + 1) % FSTEP_RUN;
    s->last_cost[0] = s->last_cost[1]; s->last_cost[1] = s->last_cost[2]; s->last_cost[2] = cost;
    s->debt += shown - s->step;
    if (s->debt > FSTEP_DEBT_MAX) { s->dropped += s->debt - FSTEP_DEBT_MAX; s->debt = FSTEP_DEBT_MAX; }
    if (s->debt < -1) s->debt = -1;   // ahead (a frame shorter than its step): nothing slows the game down, so at most one vsync is remembered
    s->since += shown; s->now += shown; s->tsince += shown;
    if (s->tpend && s->tsince >= hold_max) { s->tpend = 0; s->hold = hold0; }   // the trial's run lasted
    int cap_probe = kmin < s->kmin && s->kmin <= FSTEP_MAX && s->k > kmin;
    if (cap_probe) {   // the cap rose: a probe at once, whose grace covers the clocks still set for the longer hold
        s->k = kmin; s->probes++; s->trial = FSTEP_RUN; s->probe = 1; s->grace = FSTEP_GRACE; s->tg = s->tgt = s->ttrial = 0; s->fit_run = s->late_run = 0; s->pa = s->pb = 0; s->plate = s->ptotal = 0;
    } else if (kmin < s->kmin || s->k < kmin) s->k = kmin;   // the game's own step ended, or the cap fell
    if (s->k > kmax) s->k = kmax;
    s->kmin = kmin;
    int scr = s->screen, tg_end = 0; s->screen = 0;
    if (s->tg && s->grace > 0 && !cap_probe) {   // the long grace: frames later than the longer hold would show them, or a debt the payback cannot keep, end it
        int bad = scr ? scr == 2 && shown > held + 1 + FSTEP_LATE + s->shown_slack : shown > held + 1 + FSTEP_LATE + s->shown_slack || cost > held + 1 + FSTEP_LATE;
        s->tbad = bad ? s->tbad + 1 : 0;
        if (s->tbad >= FSTEP_TBAD || s->debt + s->dropped - s->tdebt > FSTEP_DEBT_MAX / 2) {   // the rest of the ordinary grace is left (judged at once past it)
            s->grace = s->ptotal < FSTEP_GRACE ? FSTEP_GRACE - s->ptotal : 0; s->tg = 0; s->tbad = 0; s->tgends++; tg_end = !s->grace; }
    }
    int late = scr ? scr == 2 : shown > held + FSTEP_LATE + s->shown_slack || cost > held + FSTEP_LATE, grace = s->grace > 0;
    int soft = late && !scr && s->gpu > 0 && s->gpu <= FSTEP_FIT * held && cost <= held + FSTEP_LATE_SOFT && shown <= held + FSTEP_LATE_SOFT + s->shown_slack;   // the pipeline's lateness at a hold the GPU fits: no step up
    if (grace && !cap_probe) {   // the completed frame at the old cap does not consume the new hold's grace
        if (s->grace > FSTEP_GRACE / 2) s->pa += cost; else s->pb += cost;
        s->plate += late; s->ptotal++;
        if (!--s->grace && s->ramp && s->plate && s->ptotal + FSTEP_GRACE <= FSTEP_PROBE_MAX && s->pb <= (1 - FSTEP_RAMP) * s->pa) { s->grace = FSTEP_GRACE; s->pa = s->pb = 0; s->plate = 0; }   // still getting cheaper: another window
        if (!s->grace) s->tg = 0;
    }
    int settling = s->settle > 0; if (settling) s->settle--;
    if (late) { s->late++; s->late_run = grace || settling || soft ? 0 : tg_end ? FSTEP_TBAD : s->late_run + 1; s->fit_run = s->fit_miss = 0; } else s->late_run = 0;   // (a long grace ended by late frames: judged as three late frames)
    if (!(s->k > kmin && s->gpu > 0 && s->gpu <= FSTEP_FIT * (s->k - 1))) s->gfit_run = s->gfit_miss = 0;   // the GPU does not fit the shorter hold (or none known): no run
    else if (!late || soft) s->gfit_run++;
    else if (++s->gfit_miss > FSTEP_GFIT_MISS) s->gfit_run = s->gfit_miss = 0;   // a late frame: up to FSTEP_GFIT_MISS of them in a run (Ocarina of Time's Kokiri Forest at hold 3: one in ten)
    else s->gfit_run++;   // (a late frame does not end the run: the GPU fitted it)
    if (s->gpu_top > 0) { if (held != s->gtk) { s->gtk = held; s->gtn = 0; } s->gtop = s->gtn ? s->gtop + (s->gpu_top - s->gtop) / 8 : s->gpu_top; s->gtn++; }
    s->gtop_run = s->tnew && s->k - 1 > kmin && s->gtk == s->k && s->gtn >= 8 && s->gtop <= FSTEP_FIT * (s->k - 1) ? s->gtop_run + 1 : 0;
    // The cost of the frames on time (a hitch is not what the scene costs): at kmin, and at the longer hold
    if (kmin != s->ckmin) {   // another cap: its run starts over, and what held it before comes back
        if (s->ckmin >= 1 && s->ckmin <= FSTEP_MAX) {
            // A cap can end a sustained run before any hitch saved its cost. Short runs keep the earlier proven reference.
            if (s->run >= hold_max && s->crun > 0) s->cref = s->crun;
            s->cref_at[s->ckmin] = s->cref;
        }
        s->ckmin = kmin; s->run = s->crun = 0; s->cref = kmin <= FSTEP_MAX ? s->cref_at[kmin] : 0;
    }
    // A frame the screen showed on time while its cost did not fit (absorbed by present snapshots) is not what the hold costs: the probes would take it for the scene that held kmin
    int fits = !scr || cost <= held;
    if (held <= kmin) { s->run += shown; s->cn = 0; if (!late && fits && s->probe != 1) s->crun = s->crun > 0 ? s->crun + (cost - s->crun) / 32 : cost; }
    else {
        s->run = 0;
        if (held != s->ck) { s->ck = held; s->cn = 0; }
        if (!late && fits) { s->ccur = s->cn ? s->ccur + (cost - s->ccur) / 8 : cost; s->cn++; if (s->cn >= FSTEP_RUN && !grace && held <= FSTEP_MAX) { s->kheld[held] = s->ccur; s->tgfail[held] = 0; } }
    }
    // A rate below k over the last FSTEP_RUN frames (the slots not filled yet since the hold changed count as on time); the screen's verdict (present snapshots) is its own.
    // The longest frame of the window is left out: one stall is not a rate. Counted at FSTEP_SHORT_MAX it was two thirds of the limit, and with near-misses at 57 fps
    // around it the next three late frames stepped to 30 for a second (Mario Kart World on an M4 Max, 43-68 ms stalls; issue #1823)
    double omax = 0; for (int i = 0; i < FSTEP_RUN; i++) if (s->over[i] > omax) omax = s->over[i];
    int short_of_k = scr || s->no_payback || s->over_sum - omax > FSTEP_LATE * FSTEP_RUN;
    if (s->late_run >= 3 && s->k < kmax && short_of_k) {   // step up to the cost of the cheapest of the three late frames, at least one vsync
        double c3 = s->last_cost[0] < s->last_cost[1] ? s->last_cost[0] : s->last_cost[1]; if (s->last_cost[2] < c3) c3 = s->last_cost[2];
        int want = (int)ceil(c3 - 0.05);
        if (want < s->k + 1) want = s->k + 1;
        if (want > kmax) want = kmax;
        if (s->trial || s->tpend || (s->probe == 2 && s->since < hold_max)) { s->failed++; s->trial = 0; s->hold = s->hold * 2 < hold_max ? s->hold * 2 : hold_max;
            if (s->mtrial && ++s->mfail >= 3 && held <= FSTEP_MAX) s->kheld[held] = 0;   // (three failed trials by kheld: that hold's cost is no longer the scene's)
            if (s->gtrial) s->gfail++;
            if (s->tgt && held <= FSTEP_MAX) { s->tgfail[held]++; s->tfail_at[held] = s->now; } }
        else if (s->probe == 2) s->hold = hold0;   // the probe's run at kmin lasted
        if (held == kmin && s->run >= hold_max) s->cref = s->crun;   // kmin held 8 s at this cost
        s->k = want; s->ups++; s->late_run = s->fit_run = s->gfit_run = s->gfit_miss = s->gtop_run = 0; s->since = 0; s->probe = 0; s->tpend = 0; s->mtrial = s->gtrial = s->ttrial = 0; s->tg = s->tgt = s->tbad = 0;
    } else if (s->trial && !grace && !--s->trial) {   // the trial held (a probe's run at kmin is judged at the next step up)
        if (s->probe) { s->probe = 2; s->since = 0; } else { s->tpend = 1; s->tsince = 0; }
        s->mtrial = s->mfail = s->gtrial = s->gfail = s->ttrial = 0; if (s->tgt && s->k <= FSTEP_MAX) s->tgfail[s->k] = 0; s->tgt = 0; }
    // A frame also fits k − 1 while the running mean of this hold's frames on time does: single frames over the fit among frames under it are
    // what the shorter hold absorbs, and they kept the trial from ever starting
    double fitc = s->ck == s->k && s->cn && s->ccur < cost ? s->ccur : cost;
    if (!late) {
        if (s->k <= kmin) s->fit_run = s->fit_miss = 0;
        else if (fitc <= FSTEP_FIT * (s->k - 1)) s->fit_run++;
        else if (++s->fit_miss > FSTEP_MISS) s->fit_run = s->fit_miss = 0;
    }
    if (s->fit_run >= FSTEP_RUN && s->since >= s->hold && !s->trial) { s->k--; s->downs++; s->trial = FSTEP_RUN; s->fit_run = s->fit_miss = s->gfit_run = s->gfit_miss = 0; s->settle = FSTEP_SETTLE; }
    else if (s->k - 1 > kmin && s->k - 1 <= FSTEP_MAX && s->kheld[s->k - 1] > 0 && s->kheld[s->k - 1] <= FSTEP_FIT * (s->k - 1) && s->since >= s->hold && !s->trial && !s->probe) {
        s->k--; s->downs++; s->trial = FSTEP_RUN; s->mtrial = 1; s->grace = nvn_fstep_tgrace(s, s->k, kmin); s->fit_run = s->fit_miss = s->late_run = 0; s->pa = s->pb = 0; s->plate = s->ptotal = 0;   // back to a hold that held
    } else if (s->gfit_run >= FSTEP_RUN && s->k > kmin && s->gfail < 3 && s->since >= s->hold && !s->trial && !s->probe) {   // the GPU has fitted the shorter hold: try it, with a probe's grace
        s->k--; s->downs++; s->trial = FSTEP_RUN; s->gtrial = 1; s->grace = nvn_fstep_tgrace(s, s->k, kmin); s->fit_run = s->fit_miss = s->late_run = s->gfit_run = s->gfit_miss = 0; s->pa = s->pb = 0; s->plate = s->ptotal = 0;
    } else if (s->tnew && s->tgrace > 0 && s->gtop_run >= FSTEP_RUN && s->k - 1 > kmin && s->k - 1 <= FSTEP_MAX && s->since >= s->hold && !s->trial && !s->probe && !nvn_fstep_tstop(s, s->k - 1)) {
        // the GPU would fit the shorter hold at its top clock (tnew): try it with the long grace, whether or not the scene held it
        s->k--; s->downs++; s->trial = FSTEP_RUN; s->ttrial = 1; s->tnewtrials++; s->grace = nvn_fstep_tgrace(s, s->k, kmin);
        s->fit_run = s->fit_miss = s->late_run = s->gfit_run = s->gfit_miss = s->gtop_run = 0; s->pa = s->pb = 0; s->plate = s->ptotal = 0;
    } else if ((slow || nvn_fstep_same(s)) && s->k > kmin && s->since >= s->hold && !s->trial
               && !(s->probe_near && s->gpu > 0 && s->gpu * s->gpu / s->k > (s->k - 1 > kmin ? (s->near_fit_off ? FSTEP_FIT : FSTEP_NEAR_FIT) * (s->k - 1) : FSTEP_FIT * kmin))) {   // probe: straight to kmin, so the controller sees the whole deadline
        s->k = s->probe_near && s->k - 1 > kmin ? s->k - 1 : kmin; s->downs++; s->probes++; s->trial = FSTEP_RUN; s->probe = 1; s->grace = nvn_fstep_tgrace(s, s->k, kmin); s->fit_run = s->late_run = 0; s->pa = s->pb = 0; s->plate = s->ptotal = 0;
    }
    s->step = s->k + (s->debt >= 1 && s->k < smax);
    s->paid += s->step > s->k;
    return s->step;
}

// The GPU clock follows the hold too: Breath of the Wild on an iPhone went from 14.4 to about 25 ms of GPU time a frame at hold 2 with the same 4,900 draws, the CPU still on its
// performance cores, so its cost never fitted hold 1 again. The GPU counts as slowed (another reason for nvn_fstep_next's slow) when its time at a hold above kmin is at least
// FSTEP_GPU_SLOW times its time at kmin and it alone does not fit kmin (a GPU at 3 ms of 17, 6 times its time on a loading screen, is not what holds a frame back).
#define FSTEP_GPU_SLOW 1.3    // GPU time at the longer hold against its time at kmin
#define FSTEP_GPU_N 30        // frames at the longer hold before the comparison counts
#define FSTEP_GPU_PN 3        // a probe's frames at kmin after the first half of its grace before it gives a ratio
#define FSTEP_GPU_FAILS 2     // failed probes whose ratio a hold needs before the ratio decides
#define FSTEP_GPU_RMIN 0.75   // the smallest ratio a probe gives
typedef struct {
    double ref, cur, avg; int n, k, kmin, near_ref; double ref_at[FSTEP_MAX + 1];   // GPU time at kmin (running mean; of every kmin in ref_at); at the current hold k (of 8 frames, of 32) and its frame count; kmin of the last frame; near_ref: Android near probe
    double pre, post; int pre_k, pn, was, fail;   // the last probe: the time at the hold pre_k it started from (0: none to compare), its frames' GPU time at kmin and their count; nvn_fstep.probe last frame; it failed
    double ratio_at[FSTEP_MAX + 1][FSTEP_MAX + 1]; int ratio_n[FSTEP_MAX + 1][FSTEP_MAX + 1];   // [kmin][k]: GPU time at hold k against kmin's, the largest of the failed probes', and their count
} nvn_fgpu;
// The hold's ratio when it decides (0: the reference does)
static inline double nvn_fgpu_ratio(const nvn_fgpu *g) {
    return g->kmin >= 1 && g->kmin <= FSTEP_MAX && g->k >= 1 && g->k <= FSTEP_MAX && g->ratio_n[g->kmin][g->k] >= FSTEP_GPU_FAILS ? g->ratio_at[g->kmin][g->k] : 0;
}
static inline int nvn_fgpu_slow(const nvn_fgpu *g) {
    int lim = g->near_ref && g->k - 1 > g->kmin ? g->k - 1 : g->kmin;
    if (g->n < FSTEP_GPU_N || g->cur <= FSTEP_FIT * lim) return 0;
    double r = nvn_fgpu_ratio(g);
    return r > 0 ? g->cur / r <= lim : g->ref > 0 && g->ref <= lim && g->cur >= FSTEP_GPU_SLOW * g->ref;
}
static inline void nvn_fgpu_learn(nvn_fgpu *g, int kmin, int k, double t) {
    double r = t / g->post, *at = &g->ratio_at[kmin][k];
    if (r < FSTEP_GPU_RMIN) return;
    if (r > *at) *at = r;
    g->ratio_n[kmin][k]++;
}
// Once per frame, with the frame's GPU time (vsyncs; 0 = none finished yet) and the step's state the frame ran under (its hold, probe and grace)
static inline int nvn_fstep_gpu_slowed(nvn_fgpu *g, double gpu, const nvn_fstep *s, int kmin) {
    if (kmin < 1 || kmin > FSTEP_MAX) return 0;   // no reference slot for it (hle_nvn.c passes 1 or 2)
    int k = s->k ? s->k : kmin, probe = s->probe;
    if (kmin != g->kmin) g->fail = 0;   // another cap: the clocks the probe measured are not this one's
    if (probe == 1 && g->was != 1) { g->pre_k = g->kmin == kmin && g->k > kmin && g->k <= FSTEP_MAX && g->n >= FSTEP_GPU_N ? g->k : 0; g->pre = g->cur < g->avg ? g->cur : g->avg; g->post = 0; g->pn = 0; g->fail = 0; }   // a probe from hold g->k
    else if (probe != 1 && g->was == 1) g->fail = !probe && k > kmin && g->pn >= FSTEP_GPU_PN;   // it ended: failed when the hold went up again
    g->was = probe;
    if (probe == 1 && k <= kmin && gpu > 0 && s->grace <= FSTEP_GRACE / 2) { g->post = g->pn ? g->post + (gpu - g->post) / 4 : gpu; g->pn++; }   // weighted to the last frames: the clock at its highest
    g->ref = g->ref_at[kmin]; g->kmin = kmin;
    if (gpu <= 0) return nvn_fgpu_slow(g);
    if (k <= kmin) { if (probe != 1) g->ref = g->ref_at[kmin] = g->ref > 0 ? g->ref + (gpu - g->ref) / 32 : gpu; g->n = 0; g->k = k; g->fail = 0; return 0; }
    if (k != g->k) { g->k = k; g->n = 0; }
    g->n++; g->cur = g->n > 1 ? g->cur + (gpu - g->cur) / 8 : gpu; g->avg = g->n > 1 ? g->avg + (gpu - g->avg) / (g->n < 32 ? g->n : 32) : gpu;
    if (g->fail && g->n >= FSTEP_GPU_N && k <= FSTEP_MAX) {   // the failed probe's ratios: this hold's after it, and the hold it started from (the smaller time where they are one)
        double t = g->cur < g->avg ? g->cur : g->avg;
        if (k == g->pre_k) nvn_fgpu_learn(g, kmin, k, g->pre < t ? g->pre : t);
        else { nvn_fgpu_learn(g, kmin, k, t); if (g->pre_k) nvn_fgpu_learn(g, kmin, g->pre_k, g->pre); }
        g->fail = 0;
    }
    return nvn_fgpu_slow(g);
}
