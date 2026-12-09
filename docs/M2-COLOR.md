# M2 — colour and swapchain diagnostics

M2 targets the remaining symptom on the PowerVR BXM-8-256: the game runs, the
API is healthy, but the image is green / colour-swapped. Every knob is disabled
by default, so an M1 configuration behaves exactly as before unless a `PVRMINE_*`
M2 variable is set. `PVRMINE_DISABLE=1` still makes both modes fully inert.

## What the 5007 log showed

`pvrmine-5007.jsonl` (`PVRMINE_MASK_BDA=1`, `PVRMINE_PRESENT_MODE=fifo`):

| Item | Value |
|---|---|
| Events | 36,021 over 169.1 s |
| `vkQueueSubmit` begin/end pairs | 15,965 / 15,965 — no crash |
| Non-success results | 0 |
| Presents | 1,539 over 158.7 s (~9.7 fps) |
| Swapchains | 3, all `VK_FORMAT_B8G8R8A8_UNORM` + `SRGB_NONLINEAR`, 800x600 |
| Present mode | FIFO after rewrite |
| Unique shaders | 191 |

The crash seen in the older 20k-event session (submit 1495 never returned) is
gone once BDA masking and FIFO are active. That means the remaining problem is
visual, not an API failure.

The present path is not a plain `vkCmdBlitImage`: the on-screen image is written
by a DXVK swapchain-blitter fragment shader (hash `0x06338e06016127a6`, with a
variant `0x6a5594164410d595`). It fetches the swapchain image with
`OpImageFetch`, optionally applies a 1D gamma LUT, and stores a vec4 to
`o_color`. A screenshot at 2026-12-09 07:51 shows the window region as a flat
green (~RGB 2,78,2 in the dominant colour) with only small red/yellow content,
so the corruption is present in the final composited image.

## Knobs

| Variable | Default | Effect |
|---|---|---|
| `PVRMINE_SURFACE_FORMAT` | unset | Preferred surface format. Accepts a full `VK_FORMAT_*` name or an alias: `bgra8`, `bgra8_srgb`, `rgba8`, `rgba8_srgb`, `argb8`, `rgb10a2`, `b10g11r11`, `rgba16f`, `rgba32f`. |
| `PVRMINE_SURFACE_FORMAT_HIDE` | `1` | When a format is set, remove competing 8-bit formats from `vkGetPhysicalDeviceSurfaceFormats*`. Set to `0` to only reorder. |
| `PVRMINE_SHADER_SWIZZLE` | unset | Rewrite the selected fragment output: `out = vec4(in[c0], in[c1], in[c2], in[c3])`. Components are `r`, `g`, `b`, `a`, `1` (constant 1.0) and `0` (constant 0.0). Examples: `bgra` swaps R/B, `rgba` is identity, `bgr1` forces alpha to 1. |
| `PVRMINE_SWIZZLE_HASH` | `0` | Restrict the patch to one SPIR-V module hash (decimal or `0x`). The hash is the same value printed in `shader` records and used for the `.spv` file name. |
| `PVRMINE_SWIZZLE_ALL` | `0` | Patch every vec4 location-0 fragment output instead of only modules that match the DXVK present-shader signature (fragment stage + `OpImageFetch` + one output). |
| `PVRMINE_MASK_EXT` | unset | Comma-separated device extensions removed from `vkEnumerateDeviceExtensionProperties`. Useful to force an older DXVK code path. |
| `PVRMINE_DUMP_FRAME` | `0` | Dump the presented image for this 1-based present index to `<logdir>/frame-N.ppm`. |
| `PVRMINE_DUMP_ADD_TRANSFER` | `1` | Add `VK_IMAGE_USAGE_TRANSFER_SRC_BIT` to the swapchain when it is supported, which the dump needs. |

> **0.3.1 corrections.** The original present-signature test was too broad:
> on-device testing showed DXVK game pixel shaders also use `OpImageFetch`
> (with `OpVectorShuffle`), so `bgra` patched 14 shaders and swapped the
> whole image. The signature now additionally requires a PushConstant
> block, 1–2 non-MSAA sampled images, no other resources, and only
> built-in inputs. Frame-dump failures now emit a `dump`/`failed` JSON
> event with a reason instead of only a logcat line. See
> [M3-PLAN.md](M3-PLAN.md).

## Recommended experiments

Run one change at a time and compare screenshots plus the `quirk` records.

1. **Is the swapchain image itself green?**
   ```bash
   PVRMINE_DUMP_FRAME=300 ./run-game
   ```
   Open `frame-300.ppm`. If it is already green, the bug is before presentation
   (rendering / NV12 / format decode). If it is correct, the present blit or the
   compositor is at fault.

2. **Force the opposite 8-bit surface format.**
   ```bash
   PVRMINE_SURFACE_FORMAT=bgra8 ./run-game
   PVRMINE_SURFACE_FORMAT=rgba8 ./run-game
   ```
   DXVK picks the first format from its own preference list that is still
   reported, so hiding the competing variant is what forces the choice. The
   layer never rewrites `VkSwapchainCreateInfoKHR::imageFormat` behind DXVK's
   back, because DXVK creates image views with the format it requested.

3. **Swap red and blue in the present shader.**
   ```bash
   PVRMINE_SHADER_SWIZZLE=bgra ./run-game
   ```
   This patches only the present-shaped shader. If the image becomes correct,
   the compositor and DXVK disagree about BGRA vs RGBA.

4. **Patch a specific shader only.**
   ```bash
   PVRMINE_SHADER_SWIZZLE=bgra PVRMINE_SWIZZLE_HASH=0x06338e06016127a6 ./run-game
   ```

5. **Patch every fragment output** (for the Winlator D3D9 blit path, hashes
   `0x5a27f9b9341e898e` / `0xedf5dbce3c5e82ae`, which use
   `OpImageSampleExplicitLod` and are not present-shaped):
   ```bash
   PVRMINE_SHADER_SWIZZLE=bgra PVRMINE_SWIZZLE_ALL=1 ./run-game
   ```

6. **Hide a modern extension** to force a fallback path:
   ```bash
   PVRMINE_MASK_EXT=VK_KHR_synchronization2 ./run-game
   PVRMINE_MASK_EXT=VK_EXT_robustness2 ./run-game
   ```

## Frame dump details and limits

- The dump stalls the presenting queue with `vkQueueWaitIdle`, inserts a
  `PRESENT_SRC -> TRANSFER_SRC -> PRESENT_SRC` barrier and a
  `vkCmdCopyImageToBuffer`, then presents normally. It is a diagnostic, not a
  fast path; expect one slow frame and no effect on other frames.
- Only 4-byte colour formats are decoded (`B8G8R8A8`, `R8G8B8A8`,
  `A8B8G8R8`). Other formats are skipped with a log line.
- `PVRMINE_DUMP_ADD_TRANSFER=0` leaves swapchain usage untouched. The dump then
  only works if the application already requested `TRANSFER_SRC`.
- The dump writes a `dump` JSON event with `avgR/avgG/avgB` and `greenHeavy`,
  so the log alone can show whether the frame was green.

## SPIR-V rewrite notes

- The rewrite rebuilds the module, allocating new ids above the original bound
  and updating the header bound. New constants and composite extracts are
  emitted before the first `OpFunction`.
- Index operands of `OpCompositeExtract` are literals, not ids; this is the
  classic mistake that makes `spirv-val` reject an otherwise plausible patch.
- Every `OpStore` to the chosen location-0 vec4 output is replaced. Other render
  targets (location > 0) and built-ins are left alone.
- The output of a patched module can be verified with:
  ```bash
  spirv-val frame.swz.spv
  spirv-dis frame.swz.spv | sed -n '/OpFunction/,$p'
  ```
