# Agent rules

This checkout is part of the Serenity Desktop Environment. The binding rules
live in the SDE repository's `AGENTS.md`; the two that matter here are repeated
below.

## R1: Work inside a Halcyon Linux container

All work on LibGUI/LibWM — building, testing, profiling and checking — happens
inside the Halcyon package build container (the `cbuild` build root at
`../cports/bldroot`), never on the host. See
`../serenity-desktop-environment/AGENTS.md` for the exact `podman` invocation.

## R2: safecc is the development-time checker

Use the Halcyon `safec` package's `safecc`/`safec++` for development-time
memory-safety checks:

```sh
../serenity-desktop-environment/scripts/check-safecc.sh
../serenity-desktop-environment/scripts/check-safecc.sh --scope sde
```

In `--scope sde`, both checked **headers** and checked **functions** outside
`src/unchecked/` must pass `safecc` cleanly with zero safety diagnostics and
zero allowlist refusals.

The released APK templates build with the distribution's normal clang/LLVM.
safecc is not a build or runtime dependency, and no shipped binary is built
with `-fsafe-cxx`.

## R3: AK and the SerenityOS libraries, not `std::`

safecc's suggested fixes often use the C++ standard library. In this project,
use AK and the SerenityOS libraries instead (`Vector`, `ByteString`, `Span`,
`Optional`, `OwnPtr`, `ErrorOr`, …) and keep the safety property the
suggestion was about. The full rule is in the SDE repository's `AGENTS.md`.
