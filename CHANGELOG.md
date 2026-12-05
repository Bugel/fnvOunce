# Changelog

## 1.11 (2026-12-05)

### Fixed

- **Crash after several minutes of play** (an object's data replaced by a number, e.g. while an NPC's 3D model was
  loading). The game's threads guard shared data with spinlocks that they release with a plain memory write. On a PC
  that is safe, because x86 makes every write visible to other cores in program order. The Switch's ARM cores don't,
  so another thread could see the lock as free before the data written under it, and two lists ended up sharing one
  node. The game's own code now writes memory in x86 order (ARM release stores). Writes to a thread's own stack, about
  70% of all writes, need no ordering and stay plain (`tools/stack_stores.py`), so the frame rate is the same as 1.10.
  Tested for 30 minutes with no crash; it used to crash after about 8.

### Added

- `fnv_hang.log`: if no frame is shown for 8 seconds, the game writes where each of its threads is stuck, so a freeze
  can be traced.
- The log's first lines say whether the x86 store order is on.

### Changed

- The Switch build has a `TSO` option (`TSO=0` builds without the x86 store order).

## 1.10 (2026-12-05)

### Fixed

- **Saving.** Saves were written as empty (0-byte) files. The platform layer wrote every new file in the documents
  folder under a temporary name and renamed it into place when it was closed. The game creates a save, closes it and
  opens it again to write the data, so the reopen no longer found the file and nothing was written. The platform layer
  now writes files where the game asks; the game already does its own safe `.fos.tmp` → `.fos` replace.
- **Random crashes after a few minutes of play.** Objects in rendering, physics and the menus were found overwritten
  by unrelated data. Two causes in the memory layer:
  - The game's memory manager is now replaced by the port's own heap. The game's allocator, recompiled, handed out
    memory that was still in use.
  - `VirtualFree(MEM_DECOMMIT)` now discards the pages as Windows does, so a later commit gets zeroed memory. Before,
    the game's heaps got their old contents back and took them for live data.
- **Render hang** (frozen picture, looping sound) and **pause-menu crash** after long sessions. The native alpha-pass
  sort is now off by default (`FNV_ALPHA_SORT_NATIVE=1` in `fnv_native.ini` turns it back on).

### Changed

- The parallel culling walk is off by default (`FNV_PAR_WALK=1` turns it on) until it has had the same long-session
  testing.
- The memory manager checks for use-after-free and double frees and logs them to `fnv.log` (`[memmgr]` lines). It keeps
  recently freed memory aside for a while to do that, so the game uses somewhat more memory.
- The platform layer (`port/recomp`) and the native-port layer (`fnv-native`) are now in the repository, and the README
  lists every build step. `tools/switch2/build_vkd3d.sh` builds the shader translator for Switch. A fresh clone builds
  the same `fnv.nro` as the release (only the build ID and time differ).

### Known issues

- Exit Game from the menu can hang on the way out; close the game from the HOME menu.
- A new save appears on the card a few seconds after saving.
