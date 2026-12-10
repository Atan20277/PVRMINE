# PVRMINE

[![build](https://github.com/Atan20277/PVRMINE/actions/workflows/build.yml/badge.svg)](https://github.com/Atan20277/PVRMINE/actions/workflows/build.yml)

Vulkan interception and evidence collection for **PowerVR IMG BXM-8-256** on
Android, targeting **Winlator Ludashi + DXVK** on a non-rooted
**Redmi Note 14 5G (MediaTek Dimensity 7025, arm64-v8a)**.

PVRMINE does not replace the renderer. It observes what DXVK asks the driver
for, answers the question *"is this `VkFormat`, SPIR-V capability or barrier
actually supported on this PowerVR driver?"*, and in M1 corrects the capability
lies that are provably wrong (plus an opt-in present-mode switch).

Status: **M3.3** (effective-state and indirect-argument diagnostics, safe
frame dump, depth/stencil fallbacks; on top of M1 capability clamps and M2
colour knobs).

Download: [releases](https://github.com/Atan20277/PVRMINE/releases)
— `pvrmine-arm64-v8a.zip` / `.tar.gz`, arm64-v8a, 16 KB page aligned.

---

## What it ships

| Artifact | Purpose |
|---|---|
| `libVkLayer_pvrmine.so` | Standard Vulkan layer (`VK_LAYER_PVRMINE_interceptor`). For debuggable apps or `debug.vulkan.layers`. |
| `libvulkan_pvrmine.so` | Proxy `libvulkan.so`. Works for non-debuggable Winlator/Ludashi by replacing the container library or with `LD_PRELOAD`. Supports loader and ICD mode. |
| `install-proxy.sh` / `uninstall-proxy.sh` | Safe, checksummed install/rollback inside a container library directory. |
| `tools/analyze.py` | Converts JSONL + baseline JSON into a Markdown report. |

Both entry points share one core (`src/core`), so a layer run and a proxy run
produce the same findings.

---

## How it works

```
DXVK -> Wine vulkan -> [Proxy libvulkan.so] -> real loader -> [Layer] -> Vortek/ICD -> BXM
                            \_____________________ shared core ____________________/
                              caps | formats | SPIR-V | barriers | submit | logs
```

Hooks in M1 (M0 recorder plus capability shaping):

- `vkCreateInstance`, `vkCreateDevice`, `vkDestroyDevice`
- `vkCreateImage` + exact `vkGetPhysicalDeviceImageFormatProperties2` query
- `vkCreateShaderModule` + SPIR-V header/capability/entry-point parser, `.spv` dump
- `vkCmdPipelineBarrier` and `vkCmdPipelineBarrier2` (sync2)
- `vkQueueSubmit` / `vkQueueSubmit2` (crash correlation)
- `vkQueuePresentKHR`, `vkCreateSwapchainKHR` (with present-mode override)
- `vkAllocateMemory`
- `vkGetPhysicalDeviceProperties` / `Properties2` (limit clamp)
- `vkGetPhysicalDeviceFeatures2` (optional BDA mask)
- `vkGetPhysicalDeviceMemoryProperties2` (synthetic memory budget)
- `vkEnumerateDeviceExtensionProperties` (synthetic `VK_EXT_memory_budget`, M2 masking)
- `vkGetPhysicalDeviceSurfaceFormatsKHR` / `Formats2KHR` (M2 format shaping)
- `vkCreateShaderModule` M2 output swizzle, `vkDestroySwapchainKHR` bookkeeping
- M3: pipeline creation (stage shader hashes), draw/dispatch aggregation,
  descriptor-set/push-constant tracking, YCbCr sampler logging
- M3.2: pipeline render state (topology, cull, depth/stencil, blend,
  vertex inputs), draw offsets and vertex/index buffer bindings,
  `vkCreateImageView` plane/aspect logging, queue-family tracking for the
  frame dump, and default-off `PVRMINE_FORCE_*` render-state fallbacks
- M3.3: effective (patched) pipeline-state logging, `vkCmdBindVertexBuffers2`
  and `vkCmdDraw*IndirectCount` hooks, host-visible indirect-argument
  readback, buffer/memory/map tracking, optional descriptor texture-format
  logging, `PVRMINE_FORCE_NO_STENCIL` / `PVRMINE_FORCE_DEPTH_ALWAYS`, and a
  dump path that never frees GPU-owned objects after a fence timeout

At `vkCreateDevice` the layer/proxy immediately writes a **baseline** for the
physical device: name, driver, limits, features (1.0 through 1.3), extensions,
memory heaps, and a PowerVR/DXVK format matrix (including R11G11B10 and NV12).

M1 rewrites only the values the driver reported wrongly. `PVRMINE_DISABLE=1`
makes both paths fully inert. See [docs/M1-QUIRKS.md](docs/M1-QUIRKS.md) for
the quirks and [docs/FINDINGS-TH.md](docs/FINDINGS-TH.md) for the Thai summary
of the real BXM-8-256 log analysis.

M2 adds evidence-driven colour diagnostics and remedies: surface-format
shaping, SPIR-V fragment-output swizzle, device-extension masking, and a
one-shot presented-frame dump. Every M2 knob is off by default. See
[docs/M2-COLOR.md](docs/M2-COLOR.md).

---

## Build

### GitHub Actions (recommended)

Every push to `main` builds `arm64-v8a` with NDK r27c and `spirv-tools`,
checks 16 KB page alignment and exported entry points, runs host unit tests,
and uploads `pvrmine-arm64-v8a` plus a `.tar.gz`. Tags `v*` also publish a
GitHub Release.

### Termux / host (tests only)

```bash
pkg install clang cmake ninja
./build.sh host
```

The host build compiles the same core, the layer and the proxy, then runs unit
tests for JSON, format naming and the SPIR-V parser, plus an end-to-end proxy
smoke test against a fake Vulkan library (forwarding counters and
`PVRMINE_DISABLE=1` inertness).

### Android cross build

```bash
export ANDROID_NDK_HOME=$HOME/android-ndk-r27c   # or SDK ndk/27.2.12479018
./build.sh android
```

Outputs:

```
build-android/libVkLayer_pvrmine.so
build-android/libvulkan_pvrmine.so
```

Both are linked with `-Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384`.

---

## Quick start (Winlator Ludashi, no root)

1. Download the release/artifact and copy `libvulkan_pvrmine.so` and
   `scripts/install-proxy.sh` to the device.
2. Find the container's library directory (contains the original
   `libvulkan.so`).
3. Run:

   ```bash
   sh scripts/install-proxy.sh /path/to/container/lib
   ```

4. Put the printed `PVRMINE_REAL_VULKAN` and `PVRMINE_LOG_DIR` values into the
   container's environment settings.
5. Restart the container and launch the game.
6. Verify:

   ```bash
   adb logcat -s PVRMINE
   ```

   Expected: `PVRMINE loaded component=proxy-loader ...`.

See [docs/INSTALL-PROXY.md](docs/INSTALL-PROXY.md) and
[docs/VORTEX-RECON.md](docs/VORTEX-RECON.md).

---

## Environment variables

| Variable | Default | Meaning |
|---|---|---|
| `PVRMINE_DISABLE` | `0` | `1` = no hooks, no files, original behaviour only. |
| `PVRMINE_LOG_DIR` | `$HOME/pvrmine` | Where JSONL, baseline JSON and `spv/` go. |
| `PVRMINE_REAL_VULKAN` | auto | Path to the original loader/ICD for the proxy. |
| `PVRMINE_LOG_IMAGES` | `1` | Log every `vkCreateImage`. |
| `PVRMINE_LOG_SHADERS` | `1` | Parse/dump each unique SPIR-V module. |
| `PVRMINE_LOG_BARRIERS` | `1` | Log barrier records (sampled after 200). |
| `PVRMINE_CLAMP_LIMITS` | `1` | M1: clamp inflated descriptor/allocation limits. |
| `PVRMINE_MEMORY_BUDGET` | `1` | M1: synthesize `VK_EXT_memory_budget`. |
| `PVRMINE_MASK_BDA` | `0` | M1: report `bufferDeviceAddress=false`. |
| `PVRMINE_PRESENT_MODE` | unset | M1: `fifo`, `immediate` or `mailbox`. |
| `PVRMINE_SURFACE_FORMAT` | unset | M2: preferred `VK_FORMAT_*` or alias (`bgra8`, `rgba8`, `rgba16f`, ...). |
| `PVRMINE_SURFACE_FORMAT_HIDE` | `1` | M2: hide competing 8-bit formats when a surface format is set. |
| `PVRMINE_SHADER_SWIZZLE` | unset | M2: patch fragment output, e.g. `bgra` (swap R/B), `rgba`, `1bgr`. |
| `PVRMINE_SWIZZLE_HASH` | `0` | M2: restrict the swizzle to one decimal or `0x` SPIR-V hash. |
| `PVRMINE_SWIZZLE_ALL` | `0` | M2: patch every vec4 location-0 fragment output, not just the present shader. |
| `PVRMINE_MASK_EXT` | unset | M2: comma-separated device extensions to hide (e.g. `VK_KHR_synchronization2`). |
| `PVRMINE_DUMP_FRAME` | `0` | M2: dump this 1-based presented frame to `<logdir>/frame-N.ppm`. |
| `PVRMINE_DUMP_FRAMES` | unset | M3.2: comma-separated frame list, e.g. `300,1200,2400` (overrides `DUMP_FRAME`). |
| `PVRMINE_DUMP_ADD_TRANSFER` | `1` | M2: add `TRANSFER_SRC` to the swapchain when dumping is enabled. |
| `PVRMINE_LOG_PIPELINES` | `1` | M3: log pipeline creation with stage shader hashes and render state. |
| `PVRMINE_LOG_DRAWS` | `1` | M3: per-pipeline draw summary on present. |
| `PVRMINE_LOG_VIEWS` | `1` | M3.2: log `vkCreateImageView` format/aspect (NV12 plane diagnosis). |
| `PVRMINE_LOG_BINDINGS` | `1` | M3.2: track vertex/index buffer bindings for draw summaries. |
| `PVRMINE_MASK_FEATURES` | unset | M3: hide named feature bits, e.g. `shaderDrawParameters,shaderClipDistance`. |
| `PVRMINE_FORCE_CULL_NONE` | `0` | M3.2: force `VK_CULL_MODE_NONE` (tests winding/culling loss). |
| `PVRMINE_FORCE_WIREFRAME` | `0` | M3.2: force `VK_POLYGON_MODE_LINE` (tests unshaded geometry). |
| `PVRMINE_FORCE_OPAQUE` | `0` | M3.2: disable blending (tests transparent-pass loss). |
| `PVRMINE_FORCE_FRONT_FACE` | unset | M3.2: `cw` or `ccw` front-face override. |
| `PVRMINE_FORCE_NO_STENCIL` | `0` | M3.3: force `stencilTestEnable=false` (tests stencil masking). |
| `PVRMINE_FORCE_DEPTH_ALWAYS` | `0` | M3.3: depth test on, compare `ALWAYS` (tests depth loss). |
| `PVRMINE_LOG_DESCRIPTORS` | `0` | M3.3: log sampled-image descriptor writes with view format. |
| `PVRMINE_LOG_INDIRECT_ARGS` | `1` | M3.3: read host-visible indirect args and log `draw/indirect-args`. |

---

## Logs

```
$PVRMINE_LOG_DIR/
  pvrmine-<pid>.jsonl          structured events
  pvrmine-baseline-<id>.json   full BXM baseline
  pvrmine-loaded.txt           injection marker + mode
  spv/<hash>.spv               unique shader modules
```

Report:

```bash
python3 tools/analyze.py $PVRMINE_LOG_DIR -o report.md
```

In the downloadable release/artifact the same script is at `scripts/analyze.py`.

Schema: [docs/LOG-FORMAT.md](docs/LOG-FORMAT.md).
Baseline interpretation: [docs/BXM-BASELINE.md](docs/BXM-BASELINE.md).

---

## Safety and scope

- The driver runs first; PVRMINE only adjusts the structures it returns.
- No packet capture, no game memory patching, no root requirement.
- Logs can grow quickly with shader-heavy games; disable individual categories
  with `PVRMINE_LOG_*` or remove old files.
- `PVRMINE_DISABLE=1` disables every quirk and every log write.
- M1 does not rewrite images, shaders, pipelines or barriers. A compositor-level
  BGRA/RGBA or sRGB swap is outside what a Vulkan layer can fix; M1 gives you
  the present-mode switch and the format evidence to prove it.

Third-party headers: Vulkan-Headers (Apache-2.0) and SPIRV-Headers (MIT),
fetched at a pinned `vulkan-sdk-1.4.363.0` tag.
