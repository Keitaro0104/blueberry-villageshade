# Notes for agents working in this repository

This project is built by a non-programmer owner directing AI assistants
(Muse, in more than one session/tool). These notes are how any assistant
picks the work up cold. The owner decides; assistants type and teach.

## What this is

A single-game Android launcher + native runtime for **Village in the Shade**
(Nintendo Switch, title ID `0100254027E50000`), modelled on RavenXior's
FoMT/AWL ports, with nx2Arm and Banana/Peanuts Native as further references.
Design contract and roadmap: `README.md` and `docs/LAUNCHER-ANATOMY.md`.

## Hard rules

- **Bring your own game.** Never commit game files, keys, firmware, or
  anything extracted from them. The exefs build ID of the owner's dump
  (main: `4c36bd67effc6f7a51f6fb85715c60b69c4cd0db`) is a fact, not content.
- **Small steps, one rung at a time** (S1, S2, ... in the README). Do not
  start the next rung without the owner's go-ahead. Pull requests stay,
  but the assistant merges each one itself once CI is green; the owner
  only tests APKs and gives the go-ahead (owner's decision, 2026-12-02).
- **Launcher ↔ runtime contract is files, not IPC**: small text files in the
  data folder `SOS Village` (`config.txt`, `nx.log`, `nx.log.prev`,
  `launcher_crash.txt`). Keep Java thin; intelligence belongs in native code
  later (S5+).
- Per-build knowledge is keyed by the NSO build ID, never by "the game" in
  general — the same discipline the reference projects use.
- English in code, comments, and docs. The owner works in Indonesian; explain
  changes to him in Indonesian, in the PR or chat, not in the code.

## Build

There is no Gradle wrapper yet. CI (`.github/workflows/build.yml`) downloads
Gradle 8.10.2, builds `assembleDebug` with JDK 17 / AGP 8.6.1 / compileSdk 35,
and attaches the APK to a Release named `build-<run number>`. The APK is a
sideload test build signed with the project's fixed debug key:
`village-debug.keystore.b64` in the repo root (a throwaway debug key,
committed base64 because it is binary), decoded by `app/build.gradle` at
configuration time; cert SHA-256
9e9c77bbeb36af791a4a20f20c5e36895f5cd0a0b6ca9a2df292b75b77d6694d.
Without a fixed key each CI runner mints its own, and Android then refuses
to install updates ("package conflicts with an existing package") — that is
exactly what happened between build-1 and build-6.

## State

- S1 (launcher skeleton) shipped as v0.1.0 and passed its phone test.
- S2 shipped as v0.2.0 (PR #1, merged): `Config` + `config.txt`, data folder
  permission card.
- S3 shipped as v0.3.x (PR #2): the importer takes the exefs folder route —
  `ImportActivity` copies main/sdk/rtld/main.npdm into the data folder and
  `NsoInfo` verifies the NSO build ID (header offset 0x40) against
  `4c36bd67effc6f7a51f6fb85715c60b69c4cd0db`; the Game tab and Play enforce
  the same lock. Phone test passed 2026-12-02. Two field fixes rode along:
  v0.3.1 adds window-insets padding (Android 15/16 edge-to-edge hid the
  launcher's top row on the owner's phone) and v0.3.2 makes the import copy
  atomic via a .tmp file (a failed SAF copy had left a 0-byte main).
  No runtime yet; the .nsp/.xci importer is a later rung.
- S4 shipped as v0.4.0 (PR #3, merged): Play + the one-time Prepare step
  with a dummy runtime — `Prepare` fingerprints the exefs files into the
  marker `spirv/import.txt`, and the `:game` process shows session
  diagnostics (build ID, config.txt values, file inventory) on screen
  and in `nx.log`. Phone test passed 2026-12-02 (Prepare runs once, then
  is skipped while the files are unchanged).
- S5 direction (owner's decision, 2026-12-02): our own lean single-game
  runtime in the RavenXior style — the owner reports games through
  Peanuts run hot on his phone, while RavenXior-style ports run cool;
  Peanuts/nx2Arm stay reading references only. S5a (this code, v0.5.0):
  first native layer — `cpp/nso_inspect.c` (JNI from GameActivity) parses
  the NSO0 header and LZ4-decompresses every segment of main/sdk/rtld,
  reporting sizes + FNV-1a hashes; the same C file builds on a PC with
  -DNSO_HOST_TEST and was verified bit-exact against the owner's dump
  (main text FNV b7c745f5ddd88ced) before shipping. NDK builds happen in
  CI; the APK now carries lib/arm64-v8a/libvillage_runtime.so. Phone test
  passed 2026-12-02: all nine segment FNVs from the phone identical to
  the PC run (PR #4, merged).
- S5b (v0.6.0, PR #5, merged): the native layer maps each module into
  memory (reserve span with mmap PROT_NONE, copy segments to their
  memory offsets, mprotect text RX / rodata R / data+bss RW), verifies
  FNV from the mapped memory, then unmaps. Phone test passed 2026-12-02.
- S5c (v0.7.0, PR #6, merged): after mapping, apply same-module
  relocations (MOD0 via the word at image offset 4 → .dynamic → RELA +
  JMPREL; ABS64/GLOB_DAT/JUMP_SLOT with a locally defined symbol get
  base + st_value + addend; undefined symbols are imports, counted and
  deferred to S5d cross-module linking). Verified on the owner's dump:
  these NSOs contain zero RELATIVE entries; sdk applies 19017 and
  defers 10, main defers all 624, rtld defers 2. Phone test passed
  2026-12-02.
- S5d (v0.8.0, PR #7, merged): map all three modules at once and link
  the deferred imports by name across modules (symbol counts: DT_HASH
  nchain for main = 679, GNU-hash count for sdk = 23042, strtab-gap
  fallback for rtld = 3). Result on the owner's dump: sdk links 10/10,
  rtld 2/2, main 213/624. The 411 unresolved are almost all Nmpl
  framework symbols defined in NO module's dynamic table; main's
  DT_NEEDED names their origin — build-time .nrs import libraries
  (C:/IP043SJ/tool/NMPL_Export/.../NmplDLL.nrs and lz4.nrs, plus
  nnSdk.nss = sdk). Report them honestly; do not invent definitions.
  Phone test passed 2026-12-02.
- S5e (v0.9.0, PR #8, merged): first execution stage. All SVC instructions
  in the text segments are patched to BRK before running (64 sites on
  this dump; a raw guest SVC would enter the Linux kernel with a
  garbage syscall number in x8, so it must never execute unpatched).
  Init functions (DT_INIT + .init_array read after relocation; entries
  may be raw offsets or already-absolute — accept both) run on a
  dedicated 32 MB-stack thread; a sigaction trap (SEGV/ILL/TRAP/BUS/
  ABRT on an altstack) records signal, PC as module+offset, fault
  address and the SVC id recovered from the patch table, then
  siglongjmps out and the run stops at the first trap. The JNI side
  watches for 20 s; on timeout it reports, detaches, and deliberately
  leaks the mappings. Phone test 2026-12-02: stopped in rtld's init —
  SIGSEGV at rtld+0x1c54 (`ldr x8, [x3, #0x20]`, x3 = 0x5048, a raw
  module-relative offset into rtld's bss). rtld is the Horizon loader;
  its init expects the kernel entry contract. We replace rtld, we do
  not run it.
- S5f (v0.10.0, PR #9, merged): rtld's init is skipped; sdk (84) then
  main (458) inits run under the same trap, and the trap report also
  dumps registers x0–x8 and sp from the ucontext. Phone test
  2026-12-02: sdk's DT_INIT stopped in nn::ro::ProtectRelro (defined
  at sdk+0x150670) dereferencing 0xb85008, a raw offset its caller
  loaded from the module descriptor block at sdk+0xb685a0..0xb68680.
  Verified by census: 0 of the block's 28 slots are covered by any
  RELA/JMPREL entry; the block's values are raw offsets by design
  (init_array begin/end, MOD0, _DYNAMIC, text pointers) and fixing
  them is the loader's job. Disassembly also proved DT_INIT walks
  its own init_array after calling __nnmusl_init_dso and
  nn::ro::ProtectRelro — calling init_array entries from the loader
  (S5e/S5f) was structurally wrong; rtld calls DT_INIT only (Peanuts'
  loader.c agrees).
- S5g (v0.11.0, PR #10, merged): two changes. (1) fixup_descriptor:
  scan from the end of .dynamic — skipping zeros, small values and
  the GOT's already-absolute entries — to the descriptor block, then
  add the load base to every plausible raw offset in it (0x1000 <= v
  < span), leaving zero/small fields alone and stopping at the first
  absolute value; host census on this dump: main 36, sdk 27, rtld 7
  slots fixed. (2) Execution calls DT_INIT only (sdk at +0x400, main
  at +0x10), trapped as before with the register dump. Phone test
  2026-12-02 passed exactly as hoped: descriptor counts identical,
  DT_INIT cleared ProtectRelro and stopped at the first real kernel
  request — SVC #0x02 at sdk+0x17555c, svcSetMemoryPermission with
  x0 page-aligned, x1=0x3d000, x2=1 (Read): ProtectRelro asking to
  make the RELRO region read-only.
- S5h (v0.12.0, PR #11, merged): the trap handler becomes the start
  of the mini-kernel. When a SIGTRAP's PC matches a patched SVC
  site whose id is implemented, the handler emulates it in place,
  writes the result to x0, advances the ucontext PC past the BRK
  and returns, resuming the guest. First implemented SVC: 0x02
  SetMemoryPermission -> host mprotect on the guest mapping
  (perm bits 1/2/4 -> PROT_READ/WRITE/EXEC); a failed mprotect
  falls through to the stop-and-report path. Per-id answered
  counters print as "kernel mini" summary lines after the run.
  Anything unimplemented still stops with the register dump.
  Phone test 2026-12-03: SVC #0x02 answered once; DT_INIT stopped
  8 bytes later at SVC #0x03 (sdk+0x175564), svcSetMemoryAttribute
  with the RELRO region (data segment start, size 0x3d000) and
  mask=value=0x10 (PermissionLocked).
- S5i (v0.13.0, PR #12, merged): SVC 0x03 SetMemoryAttribute
  answered as a no-op success in the same handler branch style —
  Horizon-side attribute bookkeeping with no host equivalent. Rule
  for future SVCs: implement only what a phone log names, one SVC
  per rung, and keep the answer honest (a real host action where
  one exists, a declared no-op only where the state is purely the
  kernel's). Phone test 2026-12-03: SVC 0x02 answered once, 0x03
  twice, ProtectRelro finished, then SIGSEGV at PC=0x5b26d0 —
  VM-verified to be sdk init_array entry 0, a raw offset DT_INIT
  called as stored. The descriptor block itself was fully fixed;
  the init_array contents are a second raw table.
- S5j (v0.14.0, PR #13, merged): fixup_init_array — the same guard
  rule (0x1000 <= v < span -> add base) applied to every entry of
  each module's DT_INIT_ARRAY before execution. Host census on
  this dump: main 457, sdk 83, rtld 0 entries fixed (every entry
  was a plausible raw offset). No preinit/fini array is parsed;
  nothing calls them yet. Phone test 2026-12-03: init function 0
  ran and faulted at sdk+0x149a00, address 0x1f8 — disassembly:
  mrs x8, tpidrro_el0; ldr x8, [x8, #0x1f8]. TPIDRRO_EL0 is 0 on
  the Android host thread; the function is a musl mutex helper
  reading the thread-struct pointer at TLS+0x1f8 and the tid at
  struct+0x1b0.
- S5k (v0.15.0, PR #14, merged): guest TLS, first attempt.
  patch_tpidr_sites rewrote every mrs Xt, tpidrro_el0 (124 sites,
  all in sdk) to the TPIDR_EL0 variant, and exec_thread_main
  installed a fake TLS block in TPIDR_EL0 around each DT_INIT
  call. PHONE TEST FAILED SILENTLY: blank screen, app closed, no
  new nx.log, empty crash file. An independent review (the owner
  asked for a second AI to check the commit) found the premise
  flawed: libsigchain/ART and Bionic read TPIDR_EL0 as the HOST
  thread's identity (errno, stack guard at +0x28, pthread
  internals), so the run's first trap was delivered into machinery
  reading the fake block's zeros and the process died before
  trap_handler or any reporting ran. The patch mechanics
  themselves were verified sound (ordering, encodings, segments).
  Lesson: never lend the guest a register the host runtime treats
  as its own identity.
- S5k.1 (v0.15.1, PR #15, merged): guest TLS by fault emulation.
  TPIDR_EL0 is never written and the 124 read sites stay pristine
  (patch_tpidr_sites removed). guest_tls_setup callocs a 64 KB
  block emulating guest addresses [0, 0x10000) plus the fake
  thread struct (tid=1 at +0x1b0, struct pointer at block+0x1f8).
  trap_handler gains a SIGSEGV branch, active only while
  g_guest_running and only for PCs inside a guest module
  (g_mod_base/g_mod_span, filled by nso_exec_dir): tls_emu_access
  decodes a scalar load/store with unsigned immediate offset
  (class mask 0x3B000000 == 0x39000000), requires
  base + (imm12 << size) == fault address, performs the access
  against g_tls_block + fault address (with sign extension for
  LDRS forms), steps the PC and resumes; anything else falls
  through to the normal stop report. Redirections are counted
  (g_tls_emu, first PC kept) and printed with the mini-kernel
  summary. Decoder verified on the host against the real S5j
  faulting instruction (0xF940FD08 = ldr x8, [x8, #0x1f8]).
  GameActivity flushes nx.log right before the exec call, so a
  hard native death leaves the partial session behind.
  Phone test 2026-12-03 PASSED as a mechanism: full report,
  "TLS: 340 akses dialihkan" (first at sdk+0x149a00, the S5j
  crash site), SVC 0x02/0x03 answered, init ran deep. New stop:
  SIGSEGV with PC == fault addr == x8 == 0x5ebbac — a call
  through a raw function pointer. VM forensics: the value is
  stored only at sdk+0xb61730, in a libc++ vtable-like table
  (RTTI neighbours basic_ofstream/basic_filebuf typeinfos at
  +0xb616e0/+0xb616f8; sibling slots +0xb61728 = 0x5ebb88,
  +0xb61768/70/78 = 0x5ebc24/0x5ebc2c/0x5ebc40), and NO
  RELA/JMPREL entry covers any of those slots (checked by
  r_offset and by addend) — another rtld fixup channel outside
  the relocation tables. A blind scan of the RELRO range is NOT
  viable: 11–14k plausible-looking values there are dense
  non-pointer data.
  Known latent issues the same review flagged (pre-existing, not
  this rung): the 20 s watchdog abandons the exec thread while
  job/mods live on nso_exec_dir's stack frame; the trap handler's
  sigaction dispositions are process-wide and never restored.
- S5l (v0.16.0, PR #16, merged): the raw-offset safety net in
  trap_handler. (1) Data accesses: tls_emu_access generalised
  with a backing-base parameter — fault address < GUEST_TLS_SIZE
  goes to the TLS block as before; a larger fault address below
  the caller module's span is emulated against that module's
  image (g_data_emu counter). (2) Instruction fetches: on SIGSEGV
  with si_addr == pc >= 0x1000 (the PC is unmapped — never
  dereference it), redirect uc pc to base+offset; the module is
  the LR owner's when it covers the offset, else the single
  covering module (g_jump_emu counter). Both classes require
  g_guest_running; everything is counted and printed with the
  mini-kernel summary. The stop report also records LR
  (g_trap_lr, regs[30]) and prints a stack scan (first 96 stack
  slots, values inside a module shown as module+offset) as a
  poor man's backtrace. Phone test 2026-12-03: NO crash, but the
  20 s watchdog expired and the thread was abandoned — the run
  passed the old wall, then either drowned in emulated accesses
  or spun inside sdk init; zero evidence (the counters print
  only when a run finishes). The owner also reported the Play
  flow feels heavy: the diagnostic screen was only drawn after
  ALL work finished, so every test starts with a long blank
  screen.
- S5m (v0.17.0, PR #17, merged): visible, measured execution.
  GameActivity shows its screen first and runs the diagnostics
  on a worker thread ("village-diag"), publishing each section
  to the screen and nx.log as it completes (publish()); nx.log
  rotation now happens once per session (rotateLog in onCreate)
  instead of on every write. The native exec watchdog rises
  from 20 s to 60 s (the poll loop in nso_exec_dir: waited < 600
  at 100 ms), and the timeout branch first appends a snapshot:
  the TLS/data/jump counters plus the last-activity marker
  (g_last_act_kind 1 TLS / 2 data / 3 jump, g_last_act_pc, and
  for jumps g_last_jump_off/g_last_jump_mod), updated by every
  successful emulation in trap_handler. A hang now produces
  evidence instead of silence.
  Phone test 2026-12-04: the snapshot named the hang exactly —
  TLS 18,986,276 accesses (~316k/s), data 0, jumps 2 (the S5l
  net works), last activity a load at sdk+0x142118. VM
  dissection: that load is the node step of an intrusive-list
  walk (function entry sdk+0x1420d0; sentinel at object+0x1d0,
  head at object+0x1d8, per-node slot cleared at
  node + index*8 + 0x80) over the musl thread list inside the
  thread struct — a pthread key-clear style pass. The object is
  OUR fake thread struct; its list fields stayed zero because
  the real constructor (sdk+0x1421c4, which also writes the
  struct pointer into TLS+0x1f8 and locks the mutex at +0x1c8)
  leaves the list SELF-LINKED (stp x22, xzr at +0x1d8 and
  str x22 at +0x1d0, x22 = object+0x1d0) and never runs in our
  world. With head == 0 the walk dereferenced the null node and
  TLS emulation answered 0 forever (~9.5M laps of the
  str/ldr pair at +0x142114/+0x142118). The walk function is
  referenced once, as a raw pointer at sdk+0x757398, inside a
  packed registry table (tagged records, not a vtable).
- S5n (this code, v0.18.0): guest_tls_setup writes the self-link
  (struct+0x1d0 and struct+0x1d8 both = struct+0x1d0) so the
  walk sees an empty list. A loop detector watches the faulting
  PC stream: a period-1/2/4 cycle over the last 8 emulations
  repeating >125k times (~1M emulations, reset by answered
  SVCs) stops the run with a "detektor putaran" line instead of
  burning the 60 s watchdog. GameActivity shows an
  elapsed-seconds ticker on screen while the exec call runs
  (screen only, never the log).
