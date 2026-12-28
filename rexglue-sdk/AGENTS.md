# Downstream SDK maintenance

The upstream base is ReXGlue v0.11.0 at `a3e1d82678ca20d68d4837a8e9ee4652ff073745`.
Blitz imported its SDK fork at `6ebbd9d1f590b54f5371f0aac65c49e99ec7850f`.
Earlier history and `Blitz-Patch` trailers are available in the [former fork](https://github.com/gabrielofavero/rexglue-sdk-blitz/tree/6ebbd9d1f590b54f5371f0aac65c49e99ec7850f).
From the project root, use the project history for later changes:

```sh
git log --oneline -- rexglue-sdk/
git log -p -- rexglue-sdk/path/to/file
```

Keep engine changes here and game-specific policy in the title code. Record
platform, backend and validation scope in the commit message. Add downstream
behavior changes to the changelog.
Preserve upstream license notices and upstream build documentation.

## Upgrade upstream

1. Fetch the proposed release from `https://github.com/rexglue/rexglue-sdk.git`
   and work on a new project branch. Record the exact old and new upstream SHAs.
2. Compare the upstream release delta with the current `rexglue-sdk/` tree and
   its downstream changelog. Apply the upstream changes under `rexglue-sdk/`,
   preserving Blitz behavior where upstream has no equivalent. Record substantive
   decisions in the changelog and retain applicable legacy patch references.
3. Check dependency changes separately. The project root `.gitmodules` declares
   the SDK's third-party submodules. The MoltenVK patch and its SHA-256
   are owned by `cmake/rexglue_vulkan_stack.json`. The UWP FFmpeg wrapper
   depends on the pinned FFmpeg configuration include guard and should be
   checked against that dependency when it changes.
4. Validate a fresh recursive checkout, the SDK tests and the authorized Blitz
   builds. Check desktop and applicable mobile and console targets. Document
   any unavailable targets. Update the base in this file.

The upstream README and full SDK usage documentation are available at
[the base revision](https://github.com/rexglue/rexglue-sdk/tree/a3e1d82678ca20d68d4837a8e9ee4652ff073745).
