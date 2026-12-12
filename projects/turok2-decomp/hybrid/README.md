# Hybrid port

Recompiled functions are replaced one module at a time by native C ported
from [mgrz18/turok2-decomp](https://github.com/mgrz18/turok2-decomp) (CC0).
The game keeps running between steps, so each module can be checked in place.

- `hybrid.cmake` lists the overridden `func_<vram>`. At configure time the
  generated body is renamed to `func_<vram>_recomp` in a copy under
  `build-win/hybrid_recompiled/`; the native version takes the original symbol.
- `n64mem.h` reads and writes N64 memory (`rdram`) the same way the recompiled
  code does, so native code works on the same addresses.
- `TUROK2_HYBRID_OFF=1` at runtime sends every override back to the recompiled
  body, for A/B comparison in game.
- `tests/` holds differential tests: the native and recompiled versions run the
  same random operations on two memory copies, which must stay byte-identical.

Ported so far: CList (Construct, AddHead, AddTail, InsertBefore, InsertAfter, Remove).

Add a module: write `hybrid/<module>.c`, add its addresses to `hybrid.cmake`,
add a differential test, rebuild, and play with and without `TUROK2_HYBRID_OFF`.
