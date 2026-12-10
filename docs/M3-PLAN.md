# M3 plan — missing character and green video background

## สรุปสั้น (Thai)

ผลทดสอบ M2 (`v0.3.0-m2`, log `pvrmine-17076.jsonl`):

- `PVRMINE_SHADER_SWIZZLE=bgra` ทำให้ทั้งจอสลับ R/B (ปุ่มชมพูกลายเป็นม่วง)
  เพราะ signature เดิมกว้างเกินไป: patch ไป 14 shader ไม่ใช่เฉพาะ present
  shader — รวม shader ฉากเกมขนาด 389 KB และ MSAA resolve shader
  **แก้แล้วใน 0.3.1** (ดูหัวข้อ "M2.1 fixes" ข้างล่าง)
- พื้นหลังเมนูที่ยังเขียว: วัด pixel ได้ `(0,77,0)` คงที่ทั้งบริเวณ
  = ช่อง R/B เป็น 0 เหลือ G อย่างเดียว พื้นหลังเมนูคือวิดีโอ 2560x1440
  (NV12 `G8_B8R8_2PLANE_420_UNORM` สร้างตั้งแต่วินาทีที่ 30.8)
  สมมติฐานหลัก: YCbCr conversion ของ PowerVR พัง (คืนค่า luma ออกช่อง G)
- ตัวละครปีศาจหญิงกลางฉากไม่แสดง: log ปัจจุบัน **ไม่มี draw call /
  pipeline instrumentation** จึงพิสูจน์ไม่ได้ว่า draw ถูกข้าม, วาดแล้ว
  โปร่งใส, หรือ vertex พัง — ต้องเพิ่มใน M3 ก่อน
- frame dump ของ M2 ไม่เคยทำงาน: 0 dump events ทุก log, ไม่มีไฟล์
  `frame-300.ppm` บนเครื่อง (path ส่วนใหญ่ return เงียบ ๆ ไป logcat)
  **แก้แล้วใน 0.3.1** ให้ emit `dump/failed` พร้อมเหตุผลทุกครั้ง

## Evidence from the M2 test run (`pvrmine-17076.jsonl`)

| Item | Value |
|---|---|
| Runtime | 137.2 s, 38,783 events |
| Presents | 1,862 (~13.6 fps incl. menus) |
| Non-SUCCESS results | 1 present `VK_SUBOPTIMAL_KHR`, everything else SUCCESS |
| Shader modules | 187 created, all `VK_SUCCESS` |
| Swizzle applied | **14 unique hashes** (expected: 1–2) |
| Swapchains | 3 × BGRA8/FIFO, `transferSrcAdded=true` |
| Dump events | **0** |

Screenshot pair (menu, same scene):

| Shot | Binary/env | Menu background | Title colour |
|---|---|---|---|
| 21:17 | 0.2.0-m1 (30284) | flat `(0,77,0)` green | pink (correct) |
| 21:46:11 | 0.3.0-m2 + `bgra` (17076) | black | violet (R/B swapped) |

Measured with the PPM tooling: green-dominant pixels 22.13% → 0.03%,
G-only 21.52% → 0.03%, black 56.3% → 77.7%. The swizzle test also proves
the **swapchain main path is correct without intervention** — pink UI did
not need any channel swap.

Why the old signature misfired: DXVK emits `OpImageFetch` + `OpVectorShuffle`
for ordinary texture samples in game pixel shaders (e.g. the 389,520-byte
shader `0x8dbc795dcc42b156` fetches with `Lod` and shuffles `2 0 1`). Our old
"fragment + fetch + one vec4 output" test therefore matched most of the
game's lighting shaders plus the MSAA resolve meta shader
(`0x6bfdca99d5e8578a`, multisampled image, `gl_FragCoord`/`gl_Layer`).

## M2.1 fixes (v0.3.1-m2)

1. **Tightened present-signature** in `spirv_swizzle_fragment_output`:
   requires a PushConstant variable, 1–2 UniformConstant sampled-image
   variables (non-MSAA, non-buffer dimension), no Uniform/StorageBuffer
   resources, and only built-in fragment inputs. Verified on real modules:
   the two DXVK present shaders (`0x06338e06016127a6`,
   `0x6a5594164410d595`) still patch and pass `spirv-val`; the resolve
   shader and the large game shaders are now rejected.
2. **Frame dump now reports failures**: every early return in
   `dump_swapchain_image` (and swapchain registration) emits
   `{"cat":"dump","event":"failed","frame":N,"reason":"..."}` into the
   JSONL, not just logcat. Next run will name the exact failing step.

## Hypotheses for the remaining symptoms, ranked

### A. Menu background green — broken NV12/YCbCr path (high confidence)

- Menu background depends only on NV12 images at 2560x1440 (69 created,
  first at rel. 30.8 s) — i.e. a background video.
- Output is exactly `(0,77,0)` over the whole region: R and B are zero,
  G is a constant — the signature of a YCbCr sampler returning luma in G
  with chroma planes dropped, on the BXM-8-256 driver.
- Everything else (UI sprites, 3D room, hands) renders correctly, so the
  fault is specific to the two-plane/video path.

Decisive experiment (existing knob, no new code):

```bash
PVRMINE_MASK_BDA=1 PVRMINE_PRESENT_MODE=fifo \
PVRMINE_MASK_EXT=VK_KHR_sampler_ycbcr_conversion ./run-game
```

Masking the extension forces DXVK to sample the planes manually. If the
menu background becomes correct, hypothesis A is confirmed.

### B. Centre character missing — three candidates, need draw logging

1. **Draw never issued or pipeline failed on PVR.** No pipeline-creation
   instrumentation exists, so a `vkCreateGraphicsPipelines` failure (for
   example shaders using features the driver accepts at module level but
   rejects at pipeline level) would be invisible. Note the 21:46
   gameplay shot was taken *with* the broad swizzle active, so part of
   this symptom may be self-inflicted by M2.0.
2. **Vertex skinning collapse.** The large vertex shaders (up to 83 KB,
   `0xa1ff01491d4edd87` etc.) carry `SampledBuffer`, `DrawParameters`,
   `ClipDistance`/`CullDistance` capabilities and four D3D cbuffers.
   If bone-matrix reads (texel-buffer or cbuffer indexing on PVR)
   produce zeros/NaNs only for the skinned mesh, its triangles
   degenerate at the origin while the static room (same shader family,
   skinning branch off) still renders.
3. **Transparent-pass / alpha issue.** If the character is a blended
   transparent quad or cutout material and its alpha channel or blend
   state is mishandled, the mesh can be rasterised yet invisible.

Step 0 of M3 is a clean baseline: retest **without** any swizzle and
confirm with one screenshot + one log whether the character is still
missing. That separates M2.0 side effects from the M1 symptom.

## M3 implementation plan

### M3.0 — baseline retest (no code)

```bash
PVRMINE_MASK_BDA=1 PVRMINE_PRESENT_MODE=fifo PVRMINE_DUMP_FRAME=300 ./run-game
PVRMINE_MASK_BDA=1 PVRMINE_PRESENT_MODE=fifo \
PVRMINE_MASK_EXT=VK_KHR_sampler_ycbcr_conversion ./run-game
```

Expected: no `shader-swizzle` events (0.3.1 signature), either a
`dump/frame` event or a `dump/failed` event naming the reason, and a
screenshot pair (menu + gameplay).

### M3.1 — draw and pipeline instrumentation (`core/`)

New hooks, shared by layer and proxy, on by default only while logging:

- `vkCreateGraphicsPipelines` / `vkCreateComputePipelines`: log per-pipeline
  result + stage shader hashes (map `VkShaderModule` → hash recorded at
  `vkCreateShaderModule`). This alone reveals hypothesis B1 failures.
- `vkCmdBindPipeline`: remember current graphics/compute pipeline per
  command buffer (small map keyed by `VkCommandBuffer`).
- `vkCmdDraw` / `vkCmdDrawIndexed` / `vkCmdDrawIndirect*` /
  `vkCmdDispatch`: count per pipeline hash per submit; emit an aggregated
  `draw` event per submit (counts + first vertex/instance ranges), not one
  event per draw, to keep overhead bounded.
- `vkCmdBindDescriptorSets` and `vkCmdPushConstants`: sampled logging
  (first N per pipeline) — descriptor updates are where a zeroed bone
  buffer would show up.
- `vkCreateSampler`: decode `VkSamplerYcbcrConversionCreateInfo` from the
  pNext chain (format, plane aspect locality, chroma location) and log it,
  to pin down hypothesis A at the API level.

Host tests: fake-Vulkan smoke coverage for the new entry points, plus a
test that pipeline→shader-hash mapping survives module destruction order.

### M3.2 — remedies after diagnosis

- If A confirmed: keep the mask-ext experiment as the documented remedy;
  optionally add `PVRMINE_FALLBACK_YCBCR_MANUAL=1` doing the same masking
  internally with a clear log event.
- If B1: identify the failing capability/feature in the pipeline log and
  add a targeted mask (extension or feature bit) rather than a shader hack.
- If B2: try disabling the specific feature implicated (e.g.
  `shaderDrawParameters`, texel-buffer path) via the existing feature-mask
  mechanism; consider a SPIR-V patch that replaces texel-buffer skinning
  reads with uniform reads only if the data proves it.
- If B3: dump the character's render target via the fixed frame dump and
  compare centre pixels before/after present.

### M3.3 — frame dump hardening

- Accept a list (`PVRMINE_DUMP_FRAME=60,300,600`) so menu and gameplay are
  captured in one run.
- Dump also when the frame is submitted through a second swapchain, and
  report the swapchain format actually dumped.

## Non-goals

- Changing `VkSwapchainCreateInfoKHR::imageFormat` behind DXVK's back
  (breaks its image views) — unchanged from M2.
- Any default-on behaviour change: all M3 logging stays behind the
  existing log switches, and `PVRMINE_DISABLE=1` remains fully inert.

---

## On-device results and M3.1 status (v0.4.0-m3)

Test run `pvrmine-16547.jsonl` (0.3.1-m2, swizzle OFF,
`PVRMINE_MASK_EXT=VK_KHR_sampler_ycbcr_conversion`, `PVRMINE_DUMP_FRAME=300`):

- Mask applied correctly (`141 -> 140` extensions), yet the menu
  background stayed green and the centre character stayed missing.
  **The YCbCr-sampler hypothesis (A) is therefore rejected** as the
  (sole) cause: either DXVK samples NV12 planes manually, or the fault
  is in plane-view sampling itself. M3's `sampler/ycbcr-create` logging
  will show whether YCbCr samplers are created at all.
- Character still missing **without swizzle** — the missing character is
  an M1 symptom, not an M2 side effect. Hypotheses B1–B3 remain.
- Frame dump failed twice with `swapchain-not-registered` (now visible
  thanks to M2.1). Root causes found in code:
  1. `hook_on_device_destroy` cleared the whole swapchain registry;
     DXVK creates/destroys several devices, so the visible swapchain
     was forgotten. Fixed: never clear on device destroy.
  2. The dump trigger used per-device present counters, so "frame 300"
     fired at unrelated times on different devices. Fixed: one global
     present counter (`globalIndex` in present events).
  3. Added lazy registration at dump time using the most recent
     swapchain's format/extent as fallback.

### M3.1 implemented in v0.4.0-m3

- `vkCreateGraphicsPipelines` / `vkCreateComputePipelines` /
  `vkDestroyPipeline` hooks: per-pipeline `pipeline/create` events with
  stage shader hashes (module registry filled at `vkCreateShaderModule`)
  and the real result code — a `FAILED` pipeline that never draws is now
  directly visible.
- `vkCmdBindPipeline`, `vkCmdDraw`, `vkCmdDrawIndexed`,
  `vkCmdDrawIndirect`, `vkCmdDrawIndexedIndirect`, `vkCmdDispatch`:
  aggregated per pipeline and flushed as `draw/summary` on every present
  (draws, indexed draws, dispatches, vertices, indices, workgroups,
  last draw parameters).
- `vkCmdBindDescriptorSets` / `vkCmdPushConstants` tracked per command
  buffer and attached to the summary (`lastSets`, `lastPushSize`) — the
  place a zeroed bone buffer would show up.
- `vkCreateSampler`: logs `sampler/ycbcr-create` when a
  `VkSamplerYcbcrConversionCreateInfo` is present.
- Fallback lever `PVRMINE_MASK_FEATURES=shaderDrawParameters,shaderClipDistance,...`
  hides named feature bits in `vkGetPhysicalDeviceFeatures2` (core,
  Vulkan 1.1, 1.2 and draw-parameters structs), forcing DXVK shader
  variant fallbacks. Gated by `PVRMINE_LOG_PIPELINES` / `PVRMINE_LOG_DRAWS`.

Next on-device run (see M3.0 commands) should be analysed by: pipelines
with `FAILED` creates, pipelines with stage hashes matching the large
skinning vertex shaders (`0xa1ff01491d4edd87` etc.) and whether their
draw summaries are zero in gameplay frames, and any `sampler/ycbcr-create`
events at all.

### On-device result for v0.4.0-m3 (log 5488)

The 0.4.0-m3 run (`pvrmine-5488.jsonl`, 45.8 s, 301 presents, 14,281
events) confirmed the instrumentation works but only captured the warning
screen:

- 75 pipelines created, **0 FAILED**.
- 44 graphics/compute pipelines drew; 31 never drew (mostly compute, plus
  one graphics pipeline with vertex `0x8b930f7ac2a8abf1` / geometry
  `0x4d1cfd8b29894cec` / fragment `0xdad77e84b032a860`).
- No gameplay and no character draw: the run never left the warning
  screen. The main present path is `0xea55cd9c88b74e4e` with present blit
  fragment `0x06338e06016127a6`.
- 48 NV12 images (`G8_B8R8_2PLANE_420_UNORM`, `MUTABLE_FORMAT` +
  `EXTENDED_USAGE`, 2560x1440 / 1920x1088 / 1920x1080) appear between
  24.8 s and 40.4 s — the warning-screen video background.
- **No `sampler/ycbcr-create` events at all**, which removes the YCbCr
  conversion-sampler hypothesis completely.
- The frame-300 dump failed with `command-setup-submit-or-map-failed`
  and there is no `frame-300.ppm`; the log ends about one submit later,
  so the dump path is treated as suspect.

### M3.2 implemented in v0.4.1-m3

Goal: make the next run answer the three open questions without another
code round — *which pipeline or draw lost the character*, *does the green
already exist in the presented buffer*, and *is the missing object a
culling/blend/vertex-input problem*.

- **Dump hardening.** The dump now tracks the queue family that actually
  owns the present queue (`vkGetDeviceQueue` / `vkGetDeviceQueue2`), falling
  back to the enabled `VkDeviceCreateInfo` families before asking the
  physical device. Every setup step logs its real `VkResult`, plus a
  `DUMP ... begin family=...` line. `PVRMINE_DUMP_FRAMES=300,900,1500`
  captures several moments in one run.
- **Pipeline render state.** `pipeline/create` now includes topology,
  primitive restart, polygon mode, cull mode, front face, depth clamp,
  rasterizer discard, sample count, alpha-to-coverage/alpha-to-one,
  depth test/write/compare, stencil and depth-bounds, color attachment
  count, per-attachment blend enable and color write mask, first
  attachment blend factors, vertex binding count/stride/input rate and
  attribute count, and subpass.
- **Draw inputs.** `draw/summary` now includes `firstVertex`,
  `firstIndex`, `vertexOffset`, indirect count, bound vertex buffer count
  and first offset, index buffer bound flag/offset/type.
- **Image views.** `view/create` records image format (from the
  `vkCreateImage` registry), view format, type, aspect (`PLANE_1` for NV12
  chroma), mip/layer range and component mapping. This is the direct
  evidence for the green hypothesis.
- **Default-off A/B fallbacks** applied at `vkCreateGraphicsPipelines`:
  - `PVRMINE_FORCE_CULL_NONE=1` — draw both faces.
  - `PVRMINE_FORCE_WIREFRAME=1` — `VK_POLYGON_MODE_LINE`.
  - `PVRMINE_FORCE_OPAQUE=1` — disable blending.
  - `PVRMINE_FORCE_FRONT_FACE=cw|ccw` — flip winding.

Recommended next runs:

```sh
# Baseline: skip the warning screen, capture warning + gameplay frames.
PVRMINE_DUMP_FRAMES=300,900,1500 ./run-game

# A/B: culling or winding loss.
PVRMINE_DUMP_FRAMES=900 PVRMINE_FORCE_CULL_NONE=1 ./run-game

# A/B: transparent-pass loss.
PVRMINE_DUMP_FRAMES=900 PVRMINE_FORCE_OPAQUE=1 ./run-game
```

Do not export `PVRMINE_MASK_EXT` in these runs; the 5488 log still had
`VK_KHR_sampler_ycbcr_conversion` masked even though it changes nothing.

### M3.3 analysis — log 12678 (0.4.1-m3)

Source: `pvrmine-12678.jsonl`, 71.6 s, 301 presents, 164 pipelines,
13,736 draw summaries, one dump trigger at frame 300.

Character pipelines (all created around 64.3 s, all `SUCCESS`, all drew):

| pipeline | vertex shader | fragment shader | draws |
|---|---|---|---|
| `0xb40000703b3930a0` | `0xa1ff01491d4edd87` | `0xe9f7bb60d7329c8e` | indirect + direct |
| `0xb40000703b2dca80` | `0x62a914cbfee64d5e` | `0xe9f7bb60d7329c8e` | 4 / 3456, 2 / 1728 |
| `0xb40000703b2a2cc0` | `0x62a914cbfee64d5e` | `0xe9f7bb60d7329c8e` | 2 / 12 |
| `0xb40000703b36fd20` | `0x62a914cbfee64d5e` | `0xe9f7bb60d7329c8e` | 3 / 288 |
| `0xb40000703b2d9830` | `0x044dea618fcda306` | ... | 7 / 42, 13 / 78 |

Findings:

- The character pipeline is **not** an indirect-only path: visible
  character draws use `lastIndirectCount:0` with real index counts. The
  "indirect args are zero" theory only applies to
  `0xb40000703b3930a0` (`lastIndirectCount:1`, 8 summaries, 27 indexed
  draws, recorded index count 0).
- Fragment shader `0xe9f7bb60d7329c8e` has **no `OpKill`/`OpDemote`**,
  so alpha test/discard is not hiding the character.
- `PVRMINE_FORCE_CULL_NONE=1` patched the pipeline, but the log still
  reported `cullMode:2` because the original (unpatched) create info was
  logged. The A/B result was therefore unreadable.
- `lastVertexBindings` stayed 0 for all 13,736 draws because
  `vkCmdBindVertexBuffers2`/`EXT` was not hooked — an instrumentation gap,
  not a render cause.
- The 2.157 s freeze is the frame dump: present 299 at 69,448 ms, dump
  submit then `vkWaitForFences` returned `VK_TIMEOUT` (2 s) at 71,604 ms,
  present 300 at 71,605 ms, log ends 16 ms later. The dump blocks the
  present thread. The failed path then destroyed the fence/pool/buffer/
  memory while the GPU copy could still be pending (use-after-free risk),
  and `queueFamily:4294967295` was reported because the failure lambda
  re-resolved the present queue instead of using the pool family.

Not yet observable: indirect argument contents, real vertex bindings,
descriptor texture formats, effective stencil/depth state, framebuffer
formats of the character pass. That is exactly what M3.3 adds.

### M3.3 implemented in v0.4.2-m3

Diagnostics (default off unless noted):

- **Effective pipeline state logging.** `pipeline/create` now logs the
  patched `VkGraphicsPipelineCreateInfo` (`patched:true`) instead of the
  application's struct, and adds stencil front/back ops and masks, depth
  bounds, dynamic-rendering color/depth/stencil formats, dynamic states
  and full vertex attribute info. An A/B run is now readable.
- **Vertex binding coverage.** `vkCmdBindVertexBuffers2` and
  `vkCmdBindVertexBuffers2EXT` are hooked, so `lastVertexBindings`,
  `lastVertexFirstOffset` and `lastVertexBuffer0` are real for DXVK's
  modern path.
- **Indirect calls.** `vkCmdDrawIndirectCount(KHR)` and
  `vkCmdDrawIndexedIndirectCount(KHR)` are hooked and counted.
- **Indirect argument readback.** Buffers are tracked through
  `vkCreateBuffer`/`vkBindBufferMemory`/`vkAllocateMemory`, and
  `vkMapMemory`/`vkUnmapMemory` state is recorded so PVRMINE can read a
  host-visible indirect buffer **without** remapping DXVK's persistent
  mapping (double-map/unmap would be invalid and could break DXVK).
  `draw/summary` gains `indirectArgsKnown`, `lastIndirectIndexCount`,
  `lastIndirectInstanceCount`, `lastIndirectFirstIndex`,
  `lastIndirectVertexOffset`, `lastIndirectFirstInstance`,
  `lastIndirectCountValue`; the first four probes per pipeline also emit
  `draw/indirect-args` with the raw rows.
- **Descriptor texture formats.** `PVRMINE_LOG_DESCRIPTORS=1` emits
  `descriptor/update` with `viewFormat`, view handle, sampler and layout
  for sampled-image writes.
- **New default-off render fallbacks:** `PVRMINE_FORCE_NO_STENCIL=1`
  (`stencilTestEnable=false`) and `PVRMINE_FORCE_DEPTH_ALWAYS=1` (depth
  test on, compare `ALWAYS`). Existing `FORCE_OPAQUE`, `FORCE_CULL_NONE`
  and `FORCE_WIREFRAME` are unchanged.
- **Dump safety.** A fence timeout no longer blocks or frees GPU-owned
  objects: the dump leaks them, logs it, and disables further dumps for
  the process. The dump command pool is created on the swapchain's queue
  family and submitted on a queue that provably belongs to it, and the
  failure record reports that family. `TRANSFER_SRC` is added only when
  both the surface and the swapchain format support it (existing check).

Recommended evidence run (one baseline + one A/B):

```sh
# Baseline with indirect-args + effective state; dump off (the BXM dump
# timeout is a separate, now-safe path).
PVRMINE_DUMP_FRAMES= ./run-game

# If depth/stencil is suspected, isolate each one.
PVRMINE_FORCE_NO_STENCIL=1 ./run-game
PVRMINE_FORCE_DEPTH_ALWAYS=1 ./run-game

# Re-run culling/opacity A/B now that the logged state is the effective one.
PVRMINE_FORCE_CULL_NONE=1 ./run-game
PVRMINE_FORCE_OPAQUE=1 ./run-game

# BDA was masked in 12678; compare with the driver's real BDA path.
PVRMINE_MASK_BDA=0 ./run-game
```

Then check for the character pipelines:
`lastVertexBindings > 0`, `indirectArgsKnown:true` with non-zero
`lastIndirectIndexCount`/`lastIndirectCountValue`, and (with
`PVRMINE_LOG_DESCRIPTORS=1`) the `viewFormat` of the character's sampled
textures. A zero argument row or a `viewFormat` of
`VK_FORMAT_UNDEFINED`/depth format points at the exact missing resource.
