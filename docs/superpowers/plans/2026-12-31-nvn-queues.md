# Vulkan queue isolation implementation plan

**Goal** Preserve NVN bindings across submissions without leaking state to another queue.

**Architecture** Keep hot draw state in place. Under the submission lock, save and restore it only on a serial change. Each queue owns stable snapshots and texture pins. Keep device resources and completion order global. Tag occlusion slots with the issuing serial.

**Tech stack** C, Vulkan, LLVM MinGW, Python, Windows x64.

- [ ] Reproduce with Sword and exercise the real activation and preservation hooks in a CPU test.
- [ ] Implement the switch, invalidate pipeline memoization, isolate counter ranges and balance texture pins on teardown.
- [ ] Run the CPU test, build the Windows host, compare isolated save and restart, GPL modes and sustained replay. Record limitations and update architecture.
