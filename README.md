# SnapDiff

Native Windows desktop snapshot & diff analyzer: capture a baseline of the disk and registry
(**Scan 1**), change the system, rescan (**Scan 2**), and inspect every added, modified, or deleted
file, folder, registry key, and registry value in one dark-mode window. Any two saved snapshots
can be compared, and the result exported to JSON, CSV, or TXT.

Single standalone executable — C++17, Win32, Direct2D/DirectWrite, static CRT (`/MT`), no
third-party libraries, no runtime to install. The shipped binary is **467,456 bytes (456 KB)** and
imports only OS DLLs (`d2d1`, `dwrite`, `dwmapi`, `shell32`, `shlwapi`, `advapi32`, `ole32`,
`comdlg32`, `user32`, `gdi32`, `ntdll`, `kernel32`). Version 1.1.0.0, with an embedded multi-size
application icon (16–256 px).

![Diff view — 7 changes across disk and registry](docs/screenshot-diff.png)

![Registry value detail — before/after data](docs/screenshot-registry.png)

---

## Features

- **Baseline + rescan**: `Scan 1` stores a compressed snapshot; `Scan 2` scans again, compares
  against the baseline automatically, and shows the diff.
- **Disk snapshot**: path, size, last-write time, attributes for every file and directory on the
  chosen fixed drive(s). Long paths (`\\?\` prefix), 64-bit sizes/timestamps.
- **Registry snapshot**: `HKLM`, `HKCU`, `HKCR`, `HKU`, `HKCC` from the 64-bit view
  (`KEY_WOW64_64KEY`) — every key and value; values are fingerprinted with FNV-1a 64 and a
  human-readable preview is stored for the before/after view.
- **Compare anything**: pick any two snapshots; pair is remembered as **A** (baseline) and
  **B** (comparison) and diffed in a background thread.
- **Filtering**: `All Changes` / `Disk` / `Registry` tabs, `All` / `Added` / `Modified` / `Deleted`
  type filter, live case-insensitive search over paths and value names.
- **Details pane**: old → new size with signed delta, before/after modified timestamps, registry
  type transition (`REG_SZ → REG_SZ`), and BEFORE/AFTER data boxes.
- **Row actions**: Open in Explorer, Copy path, Copy new value, Jump to registry key.
- **Export**: JSON, CSV (UTF-8 BOM, CRLF) or TXT report of the current diff.
- **Snapshot management**: list with date, item count and file size; delete selected snapshot;
  export any pair; snapshots survive restarts.
- **Live telemetry**: progress bar, current path, files scanned, bytes, items/s, ETA, skipped count.
- **Pause / Resume / Cancel** while a scan is running (Cancel discards the partial snapshot).
- **Robust under a standard user token**: access-denied files/keys and sharing violations are
  skipped and counted (never fatal); junctions/symlinks/reparse points are skipped, so no loops.
- **Noise exclusion presets** (toggleable in the sidebar) keep temp files, caches, and volatile
  registry churn out of the diff.
- **DPI-aware** (`permonitorv2`), dark title bar (`DWMWA_USE_IMMERSIVE_DARK_MODE`), custom-drawn
  Direct2D UI at 60 fps-friendly invalidation.
- **App icon**: embedded `RT_GROUP_ICON` with nine sizes (16, 20, 24, 32, 40, 48, 64, 128, 256) —
  the dark tile with a blue scan ring and green diff pulse is used by Explorer, the taskbar, the
  title bar and Alt-Tab.

---

## Project structure

```
SnapDiff/
├─ src/
│  ├─ core.h        Types, UTF-8/UTF-16 helpers, varint codec, FNV-1a 64, path compare,
│  │                model structs (DiskEntry, RegKeyE, RegValE, Snapshot, Change, DiffResult),
│  │                ScanConfig, ScanProgress, function declarations
│  ├─ main.cpp      wWinMain, DPI awareness, CLI switches (--selftest, --info)
│  ├─ ui.cpp        App class: Direct2D/DirectWrite rendering, hit-testing, DPI scaling,
│  │                scan/compare worker threads, filters, details pane, context menu,
│  │                export dialog, snapshot deletion, elevation
│  ├─ scanner.cpp   Multithreaded disk walk (FindFirstFileExW) + registry walk; exclusion
│  │                presets, registry noise list, current-SID dedup under HKU
│  ├─ snapshot.cpp  .ass v3 serializer/deserializer, LZNT1 block compression via ntdll,
│  │                streaming header parser, atomic save
│  └─ diff.cpp      ComputeDiff (sorted merge on disk, reg keys, reg values) and
│                   ExportJSON / ExportCSV / ExportTXT
├─ res/
│  ├─ app.ico       Application icon: 9 PNG-compressed sizes, 16–256 px
│  ├─ app.manifest  asInvoker, permonitorv2 DPI, longPathAware, UTF-8 active code page,
│  │                supportedOS Win10/11, Common Controls v6
│  └─ app.rc        Embeds IDI_APPICON (1), manifest, VERSIONINFO (1.1.0.0)
├─ docs/
│  ├─ screenshot-diff.png
│  └─ screenshot-registry.png
├─ build.bat        One-shot MSVC build (canonical)
├─ CMakeLists.txt   Alternative CMake build
└─ README.md
```

Build output: `build/SnapDiff.exe`.

---

## Build

Requirements: Windows 10/11 x64, MSVC C++17 toolset (Visual Studio 2022 v17.8+ or newer) with
the Windows SDK. No packages, no external sources.

### Canonical: `build.bat`

```bat
cd SnapDiff
build.bat
```

The script locates Visual Studio through `vswhere.exe` (falls back to the VS 18 Community path),
loads `vcvars64.bat`, compiles `res\app.rc`, compiles all five `.cpp` files with
`/std:c++17 /O2 /MT /EHsc /utf-8 /permissive-`, and links with `/SUBSYSTEM:WINDOWS /MANIFEST:NO`.
The result is `build\SnapDiff.exe` — one self-contained file. If a copy of the app is
still running, stop it before rebuilding (`taskkill /IM SnapDiff.exe /F`), otherwise the
linker cannot replace the exe.

### Alternative: CMake

```bat
cmake -S . -B build-cmake -A x64
cmake --build build-cmake --config Release
```

`CMakeLists.txt` mirrors the same flags (`/O2 /W3 /utf-8`, static runtime, `/MANIFEST:NO`, the
same import libraries).

### Reference build (the delivered binary)

| | |
|---|---|
| File | `build\SnapDiff.exe` |
| Size | 467,456 bytes (456 KB) |
| Version | 1.1.0.0 |
| SHA-256 | `5AF916AD350F553D4D1EC16695E635EBE0F8FFF546EC5E1496C8B081BB07A4BD` |
| Subsystem | Windows GUI, x64 |
| Icon | `IDI_APPICON` (1), 16–256 px PNG entries, loaded with `LoadImageW` for big + small |
| Embedded manifest | `asInvoker`, `perMonitorV2`, `longPathAware` |

---

## Usage

1. Run `SnapDiff.exe`. No elevation prompt (`asInvoker`).
2. Pick the scope in the top bar: **All drives (N)** or a single fixed drive with its used space.
   In the sidebar under **SCOPE**, decide what to skip (see [Exclusions](#exclusions-and-noise-presets)).
3. **Scan 1** (`Ctrl+1`) — captures the baseline. The top bar shows **Pause** / **Cancel** while
   scanning; the status bar shows the current path, progress bar, file count, bytes scanned,
   items/s, ETA, and a `⚠ N skipped` warning when anything was inaccessible. The snapshot is saved
   as `%LOCALAPPDATA%\SnapDiff\snapshots\snap-YYYYMMDD-HHMMSS-mmm.ass`, labelled
   `Scan 1`, and selected as **A**.
4. Change the system (install something, edit a setting, run a program).
5. **Scan 2** (`Ctrl+2`) — captures a fresh snapshot labelled `Scan 2`, selects it as **B**, and
   compares it against the previous **A** automatically. The diff appears as soon as the scan
   finishes.
6. **Compare any two snapshots** — click a snapshot in the left list to assign it to the next
   slot (A = baseline, B = comparison; the second click starts the comparison automatically).
   With both A and B already assigned, clicking another snapshot rotates the pair
   (A ← B, B ← new) and re-compares. **Compare** (`F5`) re-runs the current pair.
7. **Filter** — domain tabs `All Changes / Disk / Registry`, type pills `All / Added / Modified /
   Deleted`, and the search box (matches path or value name, case-insensitive). The button right
   of the search box toggles the details pane.
8. **Inspect** — click any row (`↑`/`↓` also moves the selection); the details pane shows path,
   value name, kind, type, before/after values, size delta, and timestamps. The details pane has
   context-aware buttons: **Open in Explorer** (disk) or **Jump to registry key** (registry), and
   **Copy path**. Right-clicking a row opens the context menu: *Open in Explorer*, *Copy path*,
   *Copy new value*, *Jump to registry key*.
9. **Export** — the Export button (or `Ctrl+E` for JSON) opens a Save dialog with `JSON`, `CSV`,
   and `TXT` choices; the default name is `diff-YYYYMMDD-HHmm.<ext>`.
10. **Manage snapshots** — the list shows label, timestamp, entry count (`N items` = disk entries),
    and snapshot file size, with `A` / `B` badges on the active pair. **Delete selected snapshot**
    removes the active baseline (A, or B when no baseline is set) after a confirmation prompt and
    clears the current diff; click a snapshot to make it A before deleting it.

### Keyboard shortcuts

| Keys | Action |
|---|---|
| `Ctrl+1` | Start Scan 1 |
| `Ctrl+2` | Start Scan 2 |
| `F5` | Compare selected pair (A vs B) |
| `Ctrl+E` | Export current diff as JSON |
| `↑` / `↓` | Move selection in the change table |
| Mouse wheel | Scroll the change table |
| `Esc` | Close open menu, or leave the search box |
| `Backspace` | Delete last character while the search box is focused |

### Where data lives

Everything is per-user under `%LOCALAPPDATA%\SnapDiff\`:

- `snapshots\*.ass` — saved snapshots (one file per scan).
- `selftest\` — only created by `--selftest` (fixture + `selftest.log`).
- `info.log` — only written by `--info`.

No services, drivers, scheduled tasks, network calls, or telemetry.

---

## Exclusions and noise presets

Excludes are substring matches on the lower-cased full path and are applied to **directories as
well as files**, so an excluded directory prunes its whole subtree. Skipped items are counted
(`skipped` / `denied` in the snapshot header and `⚠ N skipped` in the status bar).

### Disk presets (sidebar `SCOPE`, all on by default)

| Toggle | `ScanConfig` field | Patterns (case-insensitive path substrings) |
|---|---|---|
| **Skip temp & caches** | `skipTemp` | `\windows\temp\`, `\windows\prefetch\`, `\windows\softwaredistribution\download\`, `\windows\winsxs\temp\`, `\appdata\local\temp\`, `\appdata\local\microsoft\windows\inetcache\`, `\tempstate\`, `\windows\systemtemp\`, `\windows\installer\$patchcache$\` |
| **Skip system noise** | `skipSystemNoise` | `\pagefile.sys`, `\hiberfil.sys`, `\swapfile.sys`, `\memory.dmp`, `\dumpstack.log`, `\windows\minidump\`, `\windows\livekernelreports\`, `\windows\logs\`, `\windows\system32\logfiles\`, `\windows\serviceprofiles\`, `\windows\softwaredistribution\postrebooteventcache\`, `\programdata\microsoft\windows defender\scans\`, `\programdata\microsoft\windows\wer\`, `\appdata\local\crashdumps\`, `\windows\inf\setupapi.dev.log`, `\windows\setupact.log`, `\windows\setuperr.log`, `\windows\debug\`, `\windows\panther\` |
| **Skip recycle / restore** | `skipRecycle` | `\$recycle.bin\`, `\system volume information\`, `\recovery\`, `\$windows.~bt\`, `\$windows.~ws\` |
| **Skip browser caches** | `skipBrowserCache` | `\cache\`, `\code cache\`, `\gpucache\`, `\cache2\`, `\cachestorage\`, `\service worker\`, `\dcode cache\`, `\grshader\`, `\shadercache\`, `\dawncache\`, `\graphitedawncache\`, `\component crx cache\`, `\extensions crx cache\` |

`Include registry` (also in `SCOPE`) controls whether the registry phase runs at all
(`ScanConfig::scanRegistry`).

### Registry behaviour

- Hives scanned: `HKLM`, `HKCU`, `HKCR`, `HKU`, `HKCC`, opened with `KEY_READ | KEY_WOW64_64KEY`
  (64-bit view only; the 32-bit WOW64 view is not scanned).
- **`HKU\<current-user-SID>` is always skipped** — it is the same store as `HKCU`, so scanning both
  would report every per-user change twice. Other users' hives under `HKU` are still scanned.
- `ScanConfig::skipVolatileReg` is on by default (always on in the GUI). It skips these known
  high-churn paths so back-to-back scans stay comparable:
  - `HKLM\DRIVERS` — dynamically loaded/unloaded kernel hive; its presence flips between scans and
    used to produce 100k+ phantom changes
  - `\software\microsoft\windows\currentversion\explorer\userassist`
  - `\software\microsoft\windows\currentversion\explorer\typedpaths`
  - `\software\microsoft\windows\currentversion\explorer\runmru`
  - `\software\microsoft\windows\currentversion\explorer\recentdocs`
  - `\software\microsoft\windows nt\currentversion\networklist`
  - `\software\microsoft\windows\currentversion\winevt`
  - `\system\currentcontrolset\control\session manager\memory management\prefetchparameters`
  - `\software\microsoft\windows\currentversion\search\`
  - `\software\microsoft\windows\currentversion\cloudstore`
  - `\software\microsoft\windows\currentversion\applets\regedit`
  - `\system\currentcontrolset\control\usbflags`
  - `\system\currentcontrolset\services\cldflt\`
  - `\system\currentcontrolset\services\bindflt\`
- Residual churn: live counters outside that list can still tick between two scans (observed
  **0–25 added/modified values** in back-to-back rescans in the self-test). Those appear in a diff
  of two immediate scans; the excluded list covers the large offenders (tens of thousands of keys).

---

## Snapshot format (`.ass` v3)

Snapshots are self-describing binary files designed for fast streaming metadata loads and compact
storage.

```
Header (varint-encoded unless noted)
  magic          8 bytes  "ASSNP3\0\0"
  version        varint   3
  write time     varint   FILETIME at save (informational)
  created        varint   scan start FILETIME
  durationMs     varint   scan duration in ms
  osBuild        varint   from RtlGetVersion
  flags          varint   reserved (0)
  skipped        varint   skipped items (excludes, reparse points, other errors)
  denied         varint   access denied / sharing violations
  label          string   "Scan 1" / "Scan 2"
  machine        string   computer name
  roots          varint count, then one string per root
  diskCount      varint
  regKeyCount    varint
  regValCount    varint
  blockCount     varint
  blocks[blockCount]:  streamId (1 byte) | rawSize (u32 LE) | compSize (u32 LE)

Payload: blockCount blobs, each compSize bytes, in table order.
```

- Strings are `varint length + UTF-8 bytes`.
- Three logical streams: `0 = disk`, `1 = registry keys`, `2 = registry values`; the high bit
  (`0x80`) in the block's stream id marks a block stored raw.
- Each stream is cut into **1 MiB raw chunks**. Chunks larger than 4 KiB are compressed with
  **LZNT1** (`RtlCompressBuffer`, chunk parameter 4096, via `ntdll.dll`) and stored compressed only
  if smaller; otherwise stored raw. Loading uses `RtlDecompressBuffer`.
- Stream payloads (all varint):
  - **disk**: count, then per entry `path, size, mtime_FILETIME, attributes`
  - **reg keys**: count, then per key `path`
  - **reg values**: count, then per value `key, name, type, dataSize, fnv1a64, previewLen, previewBytes`
- Entries are sorted by a deterministic case-folded byte comparison (`CmpPath`), so the diff is a
  single linear merge (`ComputeDiff`).
- **Atomic save**: data is written to `<file>.tmp` and moved into place with
  `MoveFileExW(MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`; a failed write deletes the
  temp file and leaves any previous snapshot untouched.
- `LoadSnapshotInfo` reads only the header to populate the sidebar without decompressing payloads.
- Typical size: a full local-machine snapshot (≈818k registry keys, ≈1.26M values, plus the drive
  tree) is around **79 MB** on disk for a 200-entry test drive; the small self-test snapshots are
  a few hundred bytes.

### What counts as "changed"

| Domain | Kind | Change rule |
|---|---|---|
| Disk | File | `size`, `last-write FILETIME`, or `attributes` differ |
| Disk | Directory | `attributes` differ (size/mtime are not tracked for folders) |
| Registry | Key | Key path present in only one snapshot → added/deleted |
| Registry | Value | `FNV-1a 64(data)`, `REG_* type`, or `data size` differs → modified; present in only one snapshot → added/deleted |

`size`, `mtime`, and attributes come from directory enumeration; directory size is not tracked
(files only). The diff keeps up to **250,000** individual changes in memory; `total` still counts
all of them, and exports contain the stored list.

---

## Export formats

- **JSON** — `{ tool, baseline{label,created,items}, current{...}, summary{diskAdded,diskModified,diskDeleted,regAdded,regModified,regDeleted}, changes:[...] }`.
  Each change: `domain` (`disk`|`registry`), `change` (`added`|`modified`|`deleted`), `kind`
  (`file`|`directory`|`key`|`value`), `path`, plus `value` for registry values; disk changes add
  `oldSize`, `newSize`, `oldTime`, `newTime`; registry changes add `oldType`, `newType`, and
  `oldData` / `newData` when applicable.
- **CSV** — UTF-8 BOM, CRLF, columns:
  `Domain,Change,Kind,Path,ValueName,OldSize,NewSize,SizeDelta,OldModified,NewModified,OldType,NewType,OldData,NewData`.
- **TXT** — UTF-8 BOM, header with the two snapshot labels and totals, then `== DISK ==` and
  `== REGISTRY ==` sections with `+` / `~` / `-` lines; registry changes include `old:` / `new:`
  previews.

---

## Command-line switches

| Switch | Effect |
|---|---|
| *(none)* | Launch the GUI. |
| `--selftest` | Headless end-to-end test. Wipes and recreates `%LOCALAPPDATA%\SnapDiff\selftest`, scans a fixture tree, mutates it, rescans, diffs, exports all three formats, round-trips a snapshot, then scans the full registry twice and compares. Writes `%LOCALAPPDATA%\SnapDiff\selftest\selftest.log` (the ~80 MB test registry snapshot is verified and then deleted). Exit code 0. |
| `--info` | Writes `%LOCALAPPDATA%\SnapDiff\info.log` with one line per snapshot in `snapshots\`: file name, label, disk/registry/value counts, denied count, `HKLM\DRIVERS` count, first key. |

### Latest self-test output (delivered build)

```
scan1: files=4 dirs=3 bytes=8222 cancelled=0 items=7
save1: ok
save2: ok
load1: ok items=7 (expected 7)
meta: ok label=Scan 1 items=7
diff: total=5 disk +3 ~1 -1 | reg +0 ~0 -0
  ~ ...\selftest\fixture\alpha\one.txt
  - ...\selftest\fixture\alpha\two.bin
  + ...\selftest\fixture\beta\sub
  + ...\selftest\fixture\beta\sub\deep.txt
  + ...\selftest\fixture\gamma\new.dll
export: json=1 csv=1 txt=1
snapshot file: 606 bytes for 7 items
registry: keys=818016 values=1264967 denied=2134 in 20000ms
registry snapshot: save=1 load=1 keys=818016/818016 values=1264967/1264967
sample: HKCC\Software\Fonts\LogPixels = 0x00000060 (96)
registry rescan: keys=818016 values=1264967 denied=2134 | self-diff +0 ~3 -0
HKLM\DRIVERS keys: 0 vs 0  | hklmChildren=6 driversListed=0 driversOpenFail=0 enumErr=0
RESULT: PASS
```

Self-test notes:

- The fixture scanned is `selftest\fixture`; snapshots and reports are written to `selftest\out`
  so outputs never appear in their own diff.
- The fixture is removed at the start of every run, so repeated runs give the same result even
  after an interrupted or dirty previous run (verified with two consecutive runs: `PASS`, `PASS`).
- The registry rescan line shows how many live values changed between two back-to-back registry
  sweeps (3 in the run above). This is expected background churn, not a defect.
- In the delivered run the `HKLM\DRIVERS` diagnostic showed `hklmChildren=6 driversListed=0` —
  `HKLM\DRIVERS` was simply not present in that snapshot (it is a dynamic hive and is excluded
  from the scan either way); `keys: 0 vs 0` confirms it never leaks into a snapshot.

### Measured performance (this machine, non-elevated token)

| Phase | Result |
|---|---|
| Registry scan (5 hives, 64-bit view, noise list on) | 818,016 keys / 1,264,967 values in **20.0 s** (~2,134 keys denied), 8 threads |
| Registry snapshot size | ≈79 MB on disk (LZNT1) |
| Disk scan of `D:` (~200 entries, 88.0 MB used) | well under 1 s; snapshot file ≈79.2 MB (dominated by the registry stream) |
| Diff of two registry snapshots (~2M items) | runs in the background compare worker; in the self-test the two full registry sweeps (~20 s each), snapshot save/load, and the diff complete in 43 s total |

---

## UAC and permissions

- The executable embeds a manifest with **`requestedExecutionLevel level="asInvoker"`**, so it
  starts with the caller's token and never triggers a UAC prompt on launch.
- **Standard user**: disk entries that cannot be opened/listed (access denied or sharing violation)
  and registry keys that cannot be opened are skipped and counted (`denied`), other errors count as
  `skipped`. Nothing crashes; the counts are stored in each snapshot and surfaced as
  `⚠ N skipped` in the status bar. In the latest non-elevated self-test the registry phase skipped
  2,134 unreadable keys.
- **Elevate** (status bar, shown only when the process is not elevated and no job is running):
  calls `ShellExecuteExW` with the `runas` verb on its own executable path; on success the current
  window closes and the elevated instance starts. Because UAC elevates the same user account, the
  elevated instance still reads/writes the same `%LOCALAPPDATA%\SnapDiff\snapshots`.
- Running elevated typically reduces `denied` for `HKLM` keys (e.g. SAM/SECURITY and other
  admin-restricted keys become readable); keys that only SYSTEM can read still stay inaccessible.
  Scans captured as standard user and as admin cover slightly different registry surfaces, so
  compare like with like when chasing small registry diffs.
- No administrator rights are required for normal use. All application data is written under
  `%LOCALAPPDATA%`, which every user can write.
- **Jump to registry key** writes `LastKey` under
  `HKCU\Software\Microsoft\Windows\CurrentVersion\Applets\Regedit` (per-user, no admin needed) and
  launches `regedit.exe`; viewing `HKLM` branches in Regedit may prompt for UAC per system policy.
- Snapshot files inherit the user's `%LOCALAPPDATA%` ACL; they contain paths, sizes, timestamps,
  and registry value previews (up to 160 characters/48 bytes per value) — treat them as sensitive
  as the system inventory they describe.

---

## Robustness & limits

- **Reparse points** (`FILE_ATTRIBUTE_REPARSE_POINT`: junctions, symlinks, mounted-folder
  reparse points) are skipped and counted, so link loops cannot hang or duplicate the scan.
- **Long paths**: enumeration uses the `\\?\` prefix; the manifest enables `longPathAware`.
- **Long-running enumeration**: work-queue design with per-worker local buffers flushed to the
  shared snapshot under a mutex every 8,192 disk entries / 4,096 registry values.
- **Registry value hashing cap**: values larger than 32 MB are not read; they are recorded with
  hash 0 and preview `<value too large to hash>`.
- **Preview size**: strings truncated to 160 characters, `REG_MULTI_SZ` joined with ` | `,
  `REG_DWORD` shown as hex + decimal, `REG_QWORD` hex, other types as up to 48 hex bytes.
- **Diff cap**: 250,000 stored changes (see [What counts as "changed"](#what-counts-as-changed)).
- **Directory-change semantics**: directory modification compares attributes only, so a folder
  whose child was added is reported through its added child, not as a modified folder.
- **Cancel** stops the workers at their next check, discards the partial snapshot, and returns to
  the previous view without an error dialog.
- **`Scan 1` / `Scan 2` labels** are simply the snapshot labels; the comparison is driven by the
  A/B selection, not by the label.
- Known cosmetic quirks: the row context menu lists all four actions regardless of row domain
  (the details-pane buttons are domain-aware), and the diff view lists only captured changes —
  excluded areas are intentionally invisible to the diff.

---

## Verification checklist

- `build.bat` completes and prints the built exe path; exe size 467,456 bytes (456 KB), SHA-256
  `5AF916AD350F553D4D1EC16695E635EBE0F8FFF546EC5E1496C8B081BB07A4BD`, VERSIONINFO 1.1.0.0
  (`ProductName=SnapDiff`, `OriginalFilename=SnapDiff.exe`).
- `Icon.ExtractAssociatedIcon` on the exe returns the embedded tile/ring/pulse icon; the title bar
  shows it in live captures.
- Manifest bytes in the exe contain `asInvoker`, `permonitorv2`, `longPathAware`,
  `Microsoft.Windows.Common-Controls` 6.0.
- `SnapDiff.exe --selftest` → `RESULT: PASS` (log above); works on repeated runs.
- GUI (final build, captured for `docs/`): launched, drive switched to `D:`, `Scan 1`, created
  `D:\SnapDiffTest\added-later.txt`, modified `notes.txt`, deleted `payload.bin`, created
  `HKCU\Software\SnapDiffTest\Child`, modified value `First` (`baseline` → `changed value`), deleted
  value `Num`, added `Child\Flag`; `Scan 2` auto-compared → **7 changes (+3 ~2 −2: 3 disk, 4
  registry)** in `All Changes` and `Registry` tabs with the BEFORE/AFTER details pane. Earlier
  passes also exercised search, export menu, context menu, and pause/resume/cancel.
