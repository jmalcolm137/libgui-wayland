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
```

The released APK templates build with the distribution's normal clang/LLVM.
safecc is not a build or runtime dependency, and no shipped binary is built
with `-fsafe-cxx`.
