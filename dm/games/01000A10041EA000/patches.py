"""Compatibility patches for The Elder Scrolls V: Skyrim's main module."""
# Combines:
# 1. Scene initialization mode 7 stencil clear & audio buffer pool mutex wrappers for 1.1.404 (droidplay-core / PR #444).
# 2. Havok startup thread registration guard for v0 (1.0.12.517175) and 1.1.404.0 (seedds/nxnative).

from functools import partial

from nso_asm import ADDI, ADRP, B, BEQ, CMPR, LDP, LDP_POST, LDRX, STP, STP_PRE, STRX, SUBI

build = '0c0cac3fcf0f0beb9dcf79cb68e30739'
pool_mutex = 0x3a85800
lock_mutex, unlock_mutex = 0x12634b0, 0x12634c0
pool_wrappers = 0x1265a00   # 16-byte aligned, clear of the first 0x98 bytes of padding
# entry, its first instruction (stp x29, x30, [sp, #-N]!, moved into the wrapper), what the function does
pool_functions = [
    (0xabd428, 'fd7bbea9', 'takes an ADPCM header record (pop_front of the deque at +0x1f0)'),
    (0xabd4b8, 'fd7bbea9', 'gives an ADPCM header record back (push_back to the deque at +0x1f0)'),
    (0xabd548, 'fd7bbda9', 'takes a wave buffer (pop_front of the deque at +0x1c0) and copies the samples into it'),
    (0xabd5f0, 'fd7bbea9', 'gives a wave buffer back (push_back to the deque at +0x1c0)'),
]
ret_word = 0xd65f03c0   # ret


def bl(frm, to): return B(frm, to) | 0x80000000


def pool_wrapper(at, entry, first):
    """The words of one wrapper at `at`: lock the pool mutex, call the original function with x0-x3 as they came, unlock, return its x0."""
    w = []
    def emit(*words): w.extend(words)
    def mutex_x0(): emit(ADRP(0, at + 4 * len(w), pool_mutex)); emit(ADDI(0, 0, pool_mutex & 0xfff))
    emit(STP_PRE(29, 30, 31, -0x30), ADDI(29, 31, 0), STP(0, 1, 31, 0x10), STP(2, 3, 31, 0x20))
    mutex_x0(); emit(bl(at + 4 * len(w), lock_mutex))
    emit(LDP(0, 1, 31, 0x10), LDP(2, 3, 31, 0x20))
    tail = at + 4 * (len(w) + 8)   # after this call, the result's save, the unlock and the return
    emit(bl(at + 4 * len(w), tail))
    emit(STRX(0, 31, 0x10 // 8))
    mutex_x0(); emit(bl(at + 4 * len(w), unlock_mutex))
    emit(LDRX(0, 31, 0x10 // 8), LDP_POST(29, 30, 31, 0x30), ret_word)
    assert at + 4 * len(w) == tail
    emit(int.from_bytes(bytes.fromhex(first), 'little'))
    emit(B(at + 4 * len(w), entry + 4))
    return w


def pool_cuts():
    rows, at = [], pool_wrappers
    for entry, first, what in pool_functions:
        words = pool_wrapper(at, entry, first)
        code = b''.join(x.to_bytes(4, 'little') for x in words)
        rows.append((at, '00' * len(code), code.hex(), f'audio pool: wrapper of main+{entry:#x}, which {what}: the pool mutex held around it'))
        rows.append((entry, first, B(entry, at).to_bytes(4, 'little').hex(), f'audio pool: main+{entry:#x} enters its locked wrapper at +{at:#x}'))
        at += (len(code) + 15) & ~15
    return rows


CUTS = {
    build: [
        (0xbf7d5c, 'e3031f2a', 'e303154b', 'scene initialization mode 7: its depth clear also clears the stencil (mov w3, wzr -> neg w3, w21), which the compute pass writes only into the buffer'),
    ] + pool_cuts(),
}


def havok_startup_threads(ctx, *, frame_size, file_io_ref, input_member):
    # Both startup singletons normally enter BSThread before its Havok listener is
    # installed. If both reach it late, they leave no router for the SaveLoad thread.
    # Ignore these objects in Havok's listener for both entry and exit events.
    startup = ctx.others['game startup']
    input_init = ctx.others['input singleton initializer']
    if startup is None or input_init is None:
        return
    file_io_slot = ctx.address(startup + file_io_ref)
    input_thread = ctx.address(input_init + 0x10) + input_member
    listener = ctx.base
    prologue = SUBI(31, 31, frame_size)
    ctx.site(listener, prologue.to_bytes(4, 'little').hex())
    start = ctx.here()
    skip = start + 4 * 13
    ctx.emit(LDRX(8, 1))  # event.thread
    ctx.emit(ADRP(9, ctx.here(), file_io_slot))
    ctx.emit(LDRX(9, 9, (file_io_slot & 0xfff) // 8))  # GOT -> file I/O singleton
    ctx.emit(ADDI(9, 9, 1, sh=1))
    ctx.emit(ADDI(9, 9, 0x310))  # AsyncFileIOThread member at +0x1310
    ctx.emit(CMPR(8, 9))
    ctx.emit(BEQ(ctx.here(), skip))
    ctx.emit(ADRP(9, ctx.here(), input_thread))
    ctx.emit(ADDI(9, 9, input_thread & 0xfff))
    ctx.emit(CMPR(8, 9))
    ctx.emit(BEQ(ctx.here(), skip))
    ctx.emit(prologue)
    ctx.emit(B(ctx.here(), listener + 4))
    assert ctx.here() == skip
    ctx.emit(0x2a1f03e0)  # mov w0, wzr (continue to other listeners)
    ctx.emit(0xd65f03c0)  # ret
    ctx.put(listener, [B(listener, start)], description)


description = 'keep startup input and file I/O outside the Havok router table'

MATCH_STUBS = {'main': [
    {'name': description, 'size': 864,  # v0 (1.0.12.517175)
     'fingerprints': ['3cacce1d53cede34e974d96b9862d7ce30edce8969c17358b392ca1c18583d7d'],
     'stub': partial(havok_startup_threads, frame_size=0x50, file_io_ref=0x84, input_member=0x498),
     'others': {
         'game startup': {'size': 6164, 'fingerprints': ['044ca04724bdb8103c3dd107310f41ec7ec81f0f323771a5d2b3b84dd928a877']},
         'input singleton initializer': {'size': 252, 'fingerprints': ['62360440d22409d9aea11a473be76ebd7909a90bb1fcad529bbde067378708b7']},
     }},
    {'name': description, 'size': 856,  # update 1.1.404.0
     'fingerprints': ['d38dcdd2abbcfd0c2a84bce18b3a72fa2e6074151c259827f9dcb5295cdf3947'],
     'stub': partial(havok_startup_threads, frame_size=0x60, file_io_ref=0x88, input_member=0x490),
     'others': {
         'game startup': {'size': 6760, 'fingerprints': ['2c14c257b4994a5c5c2656956b50e6219229fc0fc42d88771eebf95c37577114']},
         'input singleton initializer': {'size': 268, 'fingerprints': ['411c3ef2f0cf0268d40416be0c16b16916b3802d19bd793b5fa6bfdf1efc6b68']},
     }},
]}

# How general each patch is and could be (dm/tools/docs_patches.py "Binding", listed in docs/agents/game-patches.md)
BINDING = [
    {'what': 'scene initialization mode 7: its depth clear also clears the stencil', 'now': 'build', 'goal': 'game', 'purpose': 'rendering',
     'why': "the game's own scene initializer; the same switch is at 1.0.12's main+0xb551c0, so a function-matched rule could carry it",
     'checked': "1.0.12 and 1.1.404's mains: the same mode table and clears (2026-11-13)"},
    {'what': "the audio buffer pool's four deque functions under one mutex", 'now': 'build', 'goal': 'game', 'purpose': 'race',
     'why': "a data race in the game's own audio pool: its free lists have no lock, and BSTaskManager and LibAudioUpdate use them at once",
     'checked': "1.1.404's main: the four functions are the only callers of the deques (8 call sites, 4 loads of the pool), the padding and the bss tail unused (2026-11-13)"},
    {'what': description, 'now': 'game', 'goal': 'game', 'purpose': 'race',
     'why': 'Skyrim starts the two helper threads before installing its Havok listener and their entry notifications can arrive after it is installed. The guard follows Skyrim’s singleton initializers',
     'checked': 'listener and singleton initialization on v0 and 1.1.404.0, a new build-ID copy of the update, and delayed-thread boot tests on the Mac'},
]
