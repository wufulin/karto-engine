# Windows x64 host

The Windows packer in scripts/build_windows_x64_from_nsp.py passes source, shared output directory and module name to dm/tools/patch_nso.py. DM_GAME identifies the title and DM_TARGET selects x64. Each module contributes a patched binary and a fixup table. The cache key includes the title and is published after all outputs exist. See dm/tools/tests/test_windows_rewrite.py.

At runtime, the x64 host calls guest allocators and NVN memory callbacks through the JIT (dm/host/hle_stack_alloc.c, dm/host/hle_oe.c, dm/gfx/nvn/hle_nvn.c). A native call to a guest address can crash before the first playable frame. The Windows build omits the POSIX local wireless implementation and reports the service unavailable through dm/host/hle_offline.c.

The Win32 adapter in dm/windows_x64/plat_windows.c provides file identity and exclusive locks for dm/host/save_sync.c. Independent DM_SAVE directories must retain independent lock identities. The Windows adapter explicitly unlocks the same byte range before closing the descriptor. Windows CRT timestamps have second precision. Cloud conflict handling and concurrent clients require separate validation. The archive traversal subset in dm/windows_x64/compat/fts.h skips dot entries and nested reparse points. Shader trailer reads in dm/gfx/msl_mount.h need a writable temporary directory.

On NVIDIA GeForce RTX 4060 Laptop GPU with driver 555.97 on Windows, dm/android/gfx_vk.c defaults external host memory import off after device loss during Sword startup. DM_VK_EXT_HOST_MEM=1 explicitly opts back in. Graphics pipeline library selection is independent. A second NVN queue can still share replay state. Short offscreen sessions cannot establish long-term rendering stability.

## Packaging process lifetime and compatibility

On Windows, dm/tools/proc_group.py assigns the launcher to a Job Object after Popen. Cancellation retains taskkill for a running launcher and terminates the job to reach children left after exit. A reader thread forwards output through a queue so the supervisor can enforce the drain timeout and terminate lingering job members. A descendant created before assignment can escape supervision. POSIX signal-based pause and resume remain unavailable on Windows. See dm/tools/tests/test_group_pipe.py for the exit, cancellation and inherited-pipe cases.

## Relative waits and thread shutdown

In dm/host/hle_thread.c, SleepThread and host hooks use a monotonic host deadline for relative sleeps. Under DM_DETCLOCK the guest clock can stay at one tick until the next present. A worker needed for that present must be able to wake independently. The order of a timeout and a competing signal can vary between replays. The replay cases in dm/host/tests/t_sync_wait.c exercise both paths with guest time pinned.

On x64, closing a thread before StartThread returns from the exit hook without a guest run loop. The host finalizes the JIT context through dm/windows_x64/x64_jit.cpp and returns from thread_main without touching the released thread object.

The x64 build emits the ARM32 fallback definitions in dm/windows_x64/plat_windows.c once to avoid duplicate COFF symbols. It retains the JIT capture hook in dm/host/hle_glslc.c. The offline GLSLC server requires native guest callbacks and follows the non-x64 startup branch in dm/host/main.c.

# Android guest memory and Vulkan shaders

On Android, `dm/host/hle_svc.c` tries the SDK 0 and low-address reservations first. If neither succeeds, a fragmented address space may still fit a smaller alias region. Without an explicit `DM_ALIAS_SIZE`, the host tries the requested size, then 64, 34 and 16 GiB within the requested range, down to the profile's nonzero `mem_alias` floor. Each attempt above the floor probes and releases an extra 16 GiB of contiguous address space. The floor itself needs no headroom. This fallback does not guarantee a mapping below 2^39. Run `make -C dm/host/tests memory-android memory-39bit` to check the tiers, overrides and Monolith region sizes.

The Vulkan mesh wrapper reuses existing invocation and workgroup built-ins. For SPIR-V 1.4 and later the compute emulation uses Block with StorageBuffer, and the spill and subgroup rewrites list their new globals in OpEntryPoint. Older compute modules retain their previous buffer and interface rules. The four corresponding `test_spv_*` suites in `dm/tools/tests` validate synthetic modules without a device.

A push to main whose head commit contains `[skip release]` skips the automatic GUI DMG release. Manual dispatch and pull request checks are unchanged.

# NVN queue state on Vulkan

The scheduler in dm/gfx/nvn/nvn_queue.inc activates a serial under the submission lock before replay. Vulkan commits each node independently (dm/android/replay_shared.inc). Previously a second queue inherited the last queue's bindings. Now dm/android/gfx_vk_queue.inc saves draw state, render targets, scissor, strides, conditional rendering and the occlusion window on a switch. A new serial starts with NVN defaults. A resumed serial advances the pipeline generation because restoring a snapshot bypasses normal dirty tracking.

The active state still lives in D, R and S. At commit, bound programs and textures move into stable per-queue storage before the job retires. Queue finalization releases that queue's texture pins under the backend lock. Query results share the existing bounded ring, with the issuing serial recorded per slot and report so completion never dereferences retired queue storage. Device resources and GPU submission order remain shared. Enabling future cross-queue coalescing would require preserving bindings before each switch.

The CPU regression in dm/android/tests/t_vk_queue.c exercises activation, reuse, interleaved samples, pin ownership and finalization. The Vulkan statistics log counts switches and restores separately.
