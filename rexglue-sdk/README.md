# ReXGlue SDK for Blitz

This directory contains the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk)
and its downstream runtime, rendering, and platform changes for Rock Band Blitz
Recompiled. The project commit selects the SDK source and its third-party pins.

See the [changelog](CHANGELOG.md) for downstream changes and
[AGENTS.md](AGENTS.md) for upstream comparison and upgrade steps.

The optional PowerPC instruction tests (`REXGLUE_BUILD_PPC_TESTS=ON`) need a
VMX128-capable `powerpc-none-elf` Binutils toolchain. Keep the tools locally in
`tools/binutils/` or point `REXGLUE_PPC_BINUTILS_DIR` at their directory.
