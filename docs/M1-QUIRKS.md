# M1 — quirks and capability shaping

M1 keeps the M0 recorder and adds a small, configurable rewrite layer for the
PowerVR/Vortek capability lies that were visible in the real BXM-8-256 logs.
Every rewrite is on top of a normal driver call: the driver runs first and only
the returned structures are adjusted.

`PVRMINE_DISABLE=1` still makes both the layer and the proxy completely inert
(no rewrite, no logging).

## What the M0 logs actually showed

Log set: 5 JSONL files, 20,575 events, one 90 s game session of 20,119 events.

| Finding | Value |
|---|---|
| Unsupported formats in the game's image creates | **0** |
| Failed `vkGetPhysicalDeviceImageFormatProperties2` queries | **0** |
| SPIR-V feature/device mismatches | **0** |
| Unique SPIR-V modules | 228 |
| Images / shaders / barriers / submits / presents | 1054 / 228 / 1498 / 8397 / 875 |
| Present rate in the long session | ~10.8 fps over 80.6 s |

Formats that the game really uses:

- `VK_FORMAT_122` is `VK_FORMAT_B10G11R11_UFLOAT_PACK32` (27 images) — HDR / R11G11B10 render target.
- `VK_FORMAT_1000156003` is `VK_FORMAT_G8_B8R8_2PLANE_420_UNORM` (94 images, all 1920x1080,
  `MUTABLE_FORMAT | EXTENDED_USAGE`, transfer + sampled) — the NV12 video plane path.
- Swapchain: `VK_FORMAT_B8G8R8A8_UNORM`, `SRGB_NONLINEAR`, mostly
  `IMMEDIATE`, 1280x720 and 800x600.

So the green screen is **not** an unsupported `VkFormat`. The three credible
causes are:

1. **NV12 / YCbCr conversion.** If the sampler's YCbCr conversion is ignored or
   the wrong plane/chroma location is used, the image shows green/purple. M1's
   expanded baseline now records the
   `VK_FORMAT_FEATURE_SAMPLED_IMAGE_YCBCR_CONVERSION_*` bits for NV12 so this can
   be confirmed on the device.
2. **Present path / color space.** `B8G8R8A8_UNORM` plus `SRGB_NONLINEAR` plus
   `IMMEDIATE` is exactly where a wrapper can swap channels, double-apply gamma,
   or hand the compositor an uninitialised buffer. A solid-green frame is a
   classic "wrong plane/format" symptom. `PVRMINE_PRESENT_MODE=fifo` is the
   safe knob to test.
3. **HDR target format.** `B10G11R11_UFLOAT_PACK32` is used for 27 images; an
   aliased/misdecoded R11G11B10 target shifts colors rather than producing a
   solid green frame.

A Vulkan layer cannot fix a compositor that swaps BGRA and RGBA. M1 therefore
fixes what is provably wrong in the capability report, adds the two missing
query extensions, and gives a switch for the present-mode hypothesis.

## Quirks

| Env var | Default | Effect |
|---|---|---|
| `PVRMINE_CLAMP_LIMITS` | `1` | Lower `UINT32_MAX` descriptor counts to 65535, `maxMemoryAllocationSize` to 1 GiB, buffer ranges to 256 MiB. |
| `PVRMINE_MEMORY_BUDGET` | `1` | Advertise `VK_EXT_memory_budget` and fill `heapBudget`/`heapUsage` from the real heaps. |
| `PVRMINE_MASK_BDA` | `0` | Report `bufferDeviceAddress=false` (and `VK_EXT_buffer_device_address` feature false) so DXVK avoids the BDA path. |
| `PVRMINE_PRESENT_MODE` | unset | `fifo`, `immediate` or `mailbox`. Rewrites `VkSwapchainCreateInfoKHR::presentMode` only if the surface lists the mode; otherwise falls back to FIFO. |

Why clamp limits: the driver reports
`maxPerStageDescriptorSampledImages = 4294967295`,
`maxPerStageDescriptorStorageImages = 4294967295` and
`maxMemoryAllocationSize = 8589934592` with a single ~7.8 GiB heap. DXVK trusts
these values for size arithmetic and allocation strategy. The clamp keeps the
reported values plausible without changing anything the driver can actually do.

Why `VK_EXT_memory_budget`: this was the only widely used DXVK query extension
missing from the 140 advertised by the BXM driver. It adds no device feature and
no create-info struct, so it can be synthesised safely: the extension is added
to `vkEnumerateDeviceExtensionProperties`, and
`vkGetPhysicalDeviceMemoryProperties2` fills the budget struct when the app
chains it. Because the real BXM driver does not implement the extension,
`vkCreateDevice` removes `VK_EXT_memory_budget` from the enabled extension list
before calling the driver; otherwise the driver would reject the whole device
with `VK_ERROR_EXTENSION_NOT_PRESENT`. The loader has already validated the
app's request against the synthetic list, so this is transparent to the app.
`VK_EXT_memory_priority` is **not** synthesised because it has a real device
feature; advertising it without driver support would be a lie.

Why mask BDA: 12 shaders use `PhysicalStorageBufferAddresses`, the baseline
claims `bufferDeviceAddress=true`, and the session died inside the last
`vkQueueSubmit` (index 1495) with no returned error. PowerVR BDA is the most
likely feature to fault there. This is opt-in because it costs performance.

## Log output

M1 adds `quirk` records to the same JSONL stream:

```json
{"cat":"quirk","event":"config","clampLimits":true,"memoryBudget":true,"maskBda":false,"presentModeSet":false,"presentMode":2}
{"cat":"quirk","event":"apply","quirk":"clamp-limits","changes":["maxPerStageDescriptorSampledImages: 4294967295 -> 65535"]}
{"cat":"quirk","event":"apply","quirk":"memory-budget","extension":"VK_EXT_memory_budget","heaps":1}
```

Swapchain records gain `requestedPresentMode` and `presentModeRewritten`.

## Suggested on-device order

```bash
# 1. Control: M1 defaults (limits + memory budget only)
PVRMINE_DISABLE=0 ./run-game

# 2. Present-mode hypothesis
PVRMINE_PRESENT_MODE=fifo ./run-game

# 3. BDA crash hypothesis
PVRMINE_MASK_BDA=1 ./run-game

# 4. Fully inert control run
PVRMINE_DISABLE=1 ./run-game
```

Compare the `quirk` records and the baseline `formatSupport` entry for
`VK_FORMAT_G8_B8R8_2PLANE_420_UNORM` between runs.

## Tests

`tests/host/test_main.cpp` covers the lower-only clamps, the synthetic extension
list, present-mode selection and the disabled path. `ctest` also keeps the M0
proxy smoke tests (`normal` and `PVRMINE_DISABLE=1`) green.
