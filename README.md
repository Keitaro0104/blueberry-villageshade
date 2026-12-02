# blueberry-villageshade

A single-game Android launcher + native runtime for **Village in the Shade**
(Nintendo Switch, title `0100254027E50000`), built by studying how RavenXior's
FoMT/AWL ports and nx2Arm work: the game's own ARM64 code will run natively,
a host layer answers its Horizon SVC/HLE calls, and NVN graphics are replayed
on Vulkan.

**Bring your own game.** This repository contains no game files, no keys, and
no extracted assets. The importer will only accept a dump from your own copy
and will verify its exact build ID before anything runs.

## Status: S1 — launcher skeleton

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

## Roadmap

- **S2** — tabs write/read `config.txt` (`NX_*` keys), hand-edited config wins.
- **S3** — importer frame: pick `.nsp`/`.xci` + `prod.keys`, verify the known
  Village exefs build ID.
- **S4** — Play + one-time Prepare step with a dummy runtime that draws a
  diagnostic screen and writes `nx.log`.
- **S5+** — the real runtime: NSO loader, kernel/SVC subset, HLE services,
  NVN over Vulkan.

## Build

CI builds the debug APK on every push (Gradle 8.10.2, JDK 17, AGP 8.6.1,
compileSdk 35, minSdk 29) and attaches it to a GitHub Release named after the
run. There is no Gradle wrapper yet; CI downloads Gradle directly.
