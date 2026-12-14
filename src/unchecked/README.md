# The unchecked Wayland/C boundary

`src/unchecked/` is the only place LibWM sees the raw Wayland C API.

## Contract

- Only files in this directory (and the headers they include) may include
  `<wayland-client.h>`, `<xkbcommon/…>`, `<linux/input…>`, `<wlr/…>` or a
  generated `*-client-protocol.h`. The checked SDE code includes
  `unchecked/WaylandApi.h` instead.
- `wl_listener` / `wl_callback` entry points live here. They are C ABI
  functions with raw `void*` owners; the checked classes keep their state and
  expose methods the callbacks call.
- The C types are opaque to the checked layer. Where practical, pass ids or
  `Span`/`StringView` across the boundary instead of raw pointers; the
  migration is incremental and the remaining raw-pointer fields are the
  boundary backlog.
- This directory is **not** checked with safecc's `-fsafe-cxx`. It is the
  trusted/unchecked layer the Safe-SerenityOS code above it calls.

## Enforcing it

`scripts/check-unchecked-boundary.sh` fails when a checked source includes a
raw Wayland/C header. Run it with the safecc check.

## Migrating

1. Move a `WaylandEvents` callback implementation from the checked `.cpp` to
   `WaylandCallbacks.cpp`; leave its declaration in `WaylandEvents.h` and the
   listener struct where it is registered.
2. Replace raw `wl_*` fields in the checked class with an id/handle and a
   boundary accessor; keep the pointer in the boundary.
3. Once a checked file no longer includes `WaylandApi.h` or uses raw C types,
   it is fully in the Safe-SerenityOS subset and `--safe-cxx` applies.
