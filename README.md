# blueberry-villageshade

A single-game Android launcher + native runtime for **Village in the Shade**
(Nintendo Switch, title `0100254027E50000`), built by studying how RavenXior's
FoMT/AWL ports and nx2Arm work: the game's own ARM64 code will run natively,
a host layer answers its Horizon SVC/HLE calls, and NVN graphics are replayed
on Vulkan.

**Bring your own game.** This repository contains no game files, no keys, and
no extracted assets. The importer will only accept a dump from your own copy
and will verify its exact build ID before anything runs.

## Status: S5n — the thread-list self-link

- `VillageApp` installs a global crash handler first; crashes land in
  `launcher_crash.txt`.
- `Launcher` with the same tab layout as the reference apps
  (Game, Tampilan, Kontrol, Touch screen, Mods, Lanjutan, Debug, RAM),
  a Play button, and a one-file log export to `Download/village-log.txt`.
- Separate processes, like the reference apps: `:import` for the importer,
  `:game` for the runtime, `:relaunch` for clean restarts.
- Launcher and runtime will only ever talk through small text files in the
  data folder `SOS Village` (`config.txt`, `nx.log`, `nx.log.prev`, ...).
  That contract is the design; there is no runtime yet.
- S3: the importer takes the folder route — pick the dump's exefs folder (or
  just its `main` file), the four exefs files are copied into the data folder,
  and `NsoInfo` reads the NSO build ID from the header (offset 0x40). The port
  accepts exactly one build, `4c36bd67effc6f7a51f6fb85715c60b69c4cd0db`,
  like the reference apps accept exactly one build per game; the Game tab and
  the Play button both enforce it. The .nsp/.xci route (NCA decryption with
  the owner's own prod.keys) is a later rung, not S3.
- S2: the Game, Tampilan and RAM tabs hold real choices (fps limit, on-screen
  gamepad, resolution scale, anti-aliasing, memory the game sees) written to
  `config.txt` as `NX_*` keys. A hand-edited `config.txt` wins: the launcher
  keeps its last written text in `launcher_last.txt` and adopts a file that
  no longer matches it. The launcher also asks for All files access on first
  run, so the data folder can be `SOS Village` on the storage root instead
  of the app folder fallback.

## Roadmap

- **S2** — done (see above).
- **S3** — done (see above): exefs folder import + build ID verification.
  The `.nsp`/`.xci` + `prod.keys` importer is a separate later rung.
- **S4** — done: Play starts the `:game` process, which runs the one-time
  Prepare step (exefs inventory fingerprinted into the marker
  `spirv/import.txt`; later runs skip it while the files are unchanged),
  reads `config.txt` the way the real runtime will, and shows the session
  diagnostics on screen and in `nx.log`.
- **S5a** — this code: the runtime path is RavenXior-style (our own lean
  single-game runtime; Peanuts/nx2Arm are reading references, not the
  base). First native step: `cpp/nso_inspect.c` opens the game's real
  NSOs from native code, parses the NSO0 header and decompresses every
  segment (LZ4), reporting sizes and FNV-1a hashes into the diagnostics.
  The decoder is host-tested against the owner's dump before shipping.
- **S5b** — the native layer also maps each module into memory the way a
  loader lays it out — reserve the span, copy the decompressed segments
  to their memory offsets, set final permissions (text RX, rodata R,
  data+bss RW), verify the bytes from the mapped memory itself, then
  release the mapping. Nothing is executed yet. Phone test passed
  2026-12-02, PR #5 merged.
- **S5c** — after mapping, the native layer applies the relocations
  whose symbols are defined inside the same module (MOD0 → .dynamic →
  RELA/JMPREL tables; slot = base + st_value + addend for
  ABS64/GLOB_DAT/JUMP_SLOT) and verifies every patched slot. Phone test
  passed 2026-12-02, PR #6 merged.
- **S5d** — all three modules are mapped at the same time and every
  deferred import is resolved by name against the defined dynamic
  symbols of all loaded modules (23724 symbols). Verified on the
  owner's dump: sdk links its remaining 10 imports, rtld its 2, and
  main links 213 of 624. The other 411 are almost all Nmpl framework
  symbols that no module's dynamic table defines — main's DT_NEEDED
  records them as build-time .nrs import libraries (NmplDLL.nrs,
  lz4.nrs, with the developer's own C:/ paths) — they are reported as
  unresolved, never faked. Phone test passed 2026-12-02, PR #7 merged.
- **S5e** — the first execution stage. Every SVC instruction in the
  text segments (64 sites on this dump) is patched to a BRK so a guest
  kernel request can never enter the Linux kernel with a garbage
  syscall number; reaching one raises a trap that reports the SVC id.
  The modules' init functions are then called in dependency order on
  a dedicated thread, each call trapped — the run stops at the first
  trap and reports where and why. A 20-second watchdog abandons a
  stuck run without unmapping under it. Phone test passed 2026-12-02:
  the run stopped inside rtld's init (SIGSEGV at rtld+0x1c54,
  dereferencing a raw module-relative offset) — rtld is the Horizon
  loader itself and expects the kernel entry contract, so it is not
  ours to run.
- **S5f** — rtld's init is skipped (this runtime replaces the
  loader; rtld's linked functions remain available as a library).
  sdk's 84 and main's 458 init functions run under the same trap, and
  the trap report now includes registers x0–x8 and sp. Phone test
  passed as a diagnosis 2026-12-02: sdk's DT_INIT stopped inside
  nn::ro::ProtectRelro dereferencing a raw offset (0xb85008) taken
  from the module's descriptor block — the block of pointers right
  after .dynamic that no relocation covers (verified 0 of 28 slots);
  fixing it up is the loader's job.
- **S5g** — the descriptor fixup (scan from the end of .dynamic,
  past the GOT, and add the load base to every raw pointer in the
  block: main 36, sdk 27, rtld 7 slots on this dump), and the
  execution now calls DT_INIT only, sdk then main — DT_INIT runs the
  module's own init_array, as rtld does on the console. Phone test
  passed 2026-12-02: DT_INIT got past ProtectRelro and stopped at
  the first real kernel request, SVC #0x02 (SetMemoryPermission,
  asking to make the RELRO region read-only).
- **S5h** — the trap becomes resumable for SVCs the mini-kernel
  knows. SVC #0x02 is answered with the host mprotect on the guest's
  own mapping (Horizon perm bits 1/2/4 map to read/write/execute),
  the result goes in x0, the PC steps over the BRK and the guest
  continues. Unknown SVCs and real faults still stop the run with
  the register report, and a summary line counts how often each SVC
  was answered. Phone test passed 2026-12-03: SVC #0x02 answered
  once, and DT_INIT stopped 8 bytes later at SVC #0x03.
- **S5i** — SVC #0x03 (SetMemoryAttribute) answered as a no-op
  success — it is Horizon kernel bookkeeping (the phone test showed
  mask=value=0x10, PermissionLocked, on the same RELRO region); the
  host keeps no equivalent state. Phone test passed 2026-12-03:
  both SVCs answered, ProtectRelro finished, and the run then
  jumped to 0x5b26d0 — verified as init_array entry 0 of sdk, still
  a raw offset.
- **S5j** — the init_array contents get the descriptor treatment —
  every plausible raw offset in each module's init_array is
  base-fixed before DT_INIT runs (main 457, sdk 83, rtld 0 entries
  on this dump). Phone test passed as a diagnosis 2026-12-03: the
  first init function ran and faulted reading the thread pointer
  (mrs tpidrro_el0 returned 0; load at TLS+0x1f8) inside a musl
  mutex helper.
- **S5k** — guest TLS, first attempt (FAILED on the phone): all
  124 mrs tpidrro_el0 read sites patched to TPIDR_EL0, a fake TLS
  block installed in that register around each DT_INIT call. The
  phone test died silently — blank screen, app closed, no new
  log. An independent review found the premise flawed: Android's
  signal chain (libsigchain/ART) and Bionic treat TPIDR_EL0 as the
  HOST thread's identity, so the run's first trap was delivered
  into machinery reading the fake block's zeros.
- **S5k.1** — guest TLS by fault emulation. TPIDR_EL0 is never
  touched and the read sites stay pristine. The guest still reads
  its thread pointer as 0 and faults on the dereference; the trap
  handler recognises a scalar load/store whose address came from
  that null base, performs the access against a 64 KB guest block
  (fake thread struct pointer at +0x1f8, tid 1 at struct+0x1b0)
  and resumes the guest, counting the redirections. GameActivity
  also flushes nx.log before the exec call now, so a hard native
  death can no longer erase the session. Phone test 2026-12-03
  PASSED as a mechanism: 340 TLS accesses redirected, init ran
  deep, then stopped at a call through a raw function pointer
  (0x5ebbac) stored in a libc++ vtable-like table that no RELA
  entry covers — the same loader-fixup family as the descriptor
  block and the init_array.
- **S5l** — this code: the raw-offset safety net. The trap handler
  now also (a) redirects an instruction fetch at a raw offset to
  base+offset (target module chosen from the return address, else
  the one covering module) and (b) emulates data accesses through
  raw offsets against the caller's module image, reusing the TLS
  decoder. Both are counted and reported like the TLS
  redirections. The trap report also gains the return address
  (LR) and a stack scan, a poor man's backtrace for the next wall.
- **S5l phone test**: no crash, but the 20 s watchdog expired and
  the thread was abandoned — the run got past the old wall and
  then either drowned in emulated accesses or spun somewhere in
  sdk init, leaving zero evidence (the counters print only at the
  end of a finished run).
- **S5m** — this code: visible, measured execution. GameActivity
  shows its screen FIRST and runs the diagnostics on a worker
  thread, publishing each section to the screen and nx.log as it
  completes — no more blank wait. The exec watchdog rises to
  60 s, and on timeout it first writes a snapshot (TLS/data/jump
  counters plus the last emulated activity) into the log, so even
  a hang produces evidence.
- **S5m phone test**: the snapshot named the hang exactly —
  TLS 18,986,276 accesses, data 0, jumps 2 (the S5l net works),
  last activity a load at sdk+0x142118. VM dissection: that load
  walks an intrusive linked list (sentinel at object+0x1d0, head
  at +0x1d8) inside the musl thread struct, clearing one key slot
  per thread. The list lives in OUR fake thread struct, whose
  list fields stayed zero — the real constructor (sdk+0x1421c4)
  leaves the list self-linked, and it never runs in our world —
  so the walk followed a null node, and TLS emulation politely
  answered 0 forever (~9.5M laps).
- **S5n** — this code: guest_tls_setup writes the self-link the
  constructor would have written (struct+0x1d0 and +0x1d8 both
  point at struct+0x1d0), so the walk sees an empty list and
  exits. Plus a loop detector: a short cycle of faulting PCs
  (period 1/2/4) repeating ~1M emulations stops the run with a
  "suspected loop" report instead of burning the watchdog; and
  the exec phase now shows an elapsed-seconds ticker on screen.
- **S5o+** — whatever the next log names, then more SVCs, HLE
  services, and NVN over Vulkan.

## Build

CI builds the debug APK on every push (Gradle 8.10.2, JDK 17, AGP 8.6.1,
compileSdk 35, minSdk 29) and attaches it to a GitHub Release named after the
run. There is no Gradle wrapper yet; CI downloads Gradle directly.
