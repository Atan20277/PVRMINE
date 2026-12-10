# Log format

All structured output is newline-delimited JSON in
`$PVRMINE_LOG_DIR/pvrmine-<pid>.jsonl`. Logcat (`PVRMINE` tag) gets a short
human summary; JSONL is the source of truth for `tools/analyze.py`.

## Files

| File | Content |
|---|---|
| `pvrmine-<pid>.jsonl` | One JSON object per line. Appended, flushed after submit records. |
| `pvrmine-baseline-<id>.json` | Device capability matrix, written once per physical device. |
| `pvrmine-loaded.txt` | Marker: component, version, pid, mode, real library. |
| `spv/<hash>.spv` | One copy of each unique SPIR-V module (FNV-1a 64 hash). |

## Common event fields

| Field | Type | Meaning |
|---|---|---|
| `ts` | number | Unix milliseconds. |
| `pid`, `tid` | number | Process/thread id. |
| `cat` | string | `meta`, `baseline`, `image`, `view`, `shader`, `barrier`, `submit`, `present`, `swapchain`, `memory`, `quirk`, `pipeline`, `draw`, `sampler`, `dump`. |
| `event` | string | Event name inside the category. |

## Events

### `meta` / `loaded`

```json
{"cat":"meta","event":"loaded","component":"proxy-loader","version":"0.2.0"}
```

### `baseline` / `captured`

```json
{"cat":"baseline","event":"captured","file":".../pvrmine-baseline-123.json"}
```

See [BXM-BASELINE.md](BXM-BASELINE.md) for the baseline document.

### `image` / `create` or `unsupported-query`

```json
{
  "cat":"image","event":"create",
  "format":"VK_FORMAT_B8G8R8A8_SRGB",
  "imageType":"2D","extent":[1920,1080,1],
  "mipLevels":1,"arrayLayers":1,"samples":"1x",
  "tiling":"OPTIMAL","usage":["COLOR_ATTACHMENT"],"flags":["MUTABLE_FORMAT"],
  "sharingMode":"EXCLUSIVE","initialLayout":0,
  "result":"SUCCESS",
  "supportQuery":"SUCCESS","supported":true,
  "sampleCounts":1,"maxExtent":[4096,4096,1],"maxResourceSize":...
}
```

`supportQuery` is the answer from
`vkGetPhysicalDeviceImageFormatProperties2` (or the Vulkan 1.0 fallback) for
the exact `format/type/tiling/usage/flags` combination. `supported:false` is a
real driver limitation, not a heuristic.

### `shader` / `create`

```json
{
  "cat":"shader","event":"create",
  "hash":"0x...","codeSize":1234,"result":"SUCCESS","parsed":true,
  "spirvVersion":"1.6","generator":"0x...","bound":42,
  "capabilities":["Shader","Int64","GroupNonUniform"],
  "extensions":["SPV_KHR_storage_buffer_storage_class"],
  "entryPoints":[{"name":"main","model":"Fragment"}],
  "issues":["Int64 but device feature shaderInt64 is false"],
  "spv":".../spv/0x....spv"
}
```

Only unique modules are emitted (deduplicated by code hash).

### `barrier` / `record`

Sampled: every barrier up to index 200, then every 500th.

```json
{
  "cat":"barrier","event":"record","index":12,"api":"vkCmdPipelineBarrier2",
  "dependencyFlags":0,"memoryBarriers":0,"bufferBarriers":0,"imageBarriers":2,
  "images":[
    {"srcStage":["COLOR_ATTACHMENT_OUTPUT"],"dstStage":["FRAGMENT_SHADER"],
     "srcAccess":["COLOR_ATTACHMENT_WRITE"],"dstAccess":["SHADER_READ"],
     "oldLayout":1000001002,"newLayout":1000001000,
     "subresourceRange":{"aspect":1,"baseMip":0,"levelCount":1,
                          "baseLayer":0,"layerCount":1}}
  ]
}
```

### `submit` / `queue`

Every submit has two records, `phase:"begin"` before the driver call and
`phase:"end"` after it, both flushed. If the process dies inside the driver,
the last `begin` without an `end` identifies the failing submit.

```json
{"cat":"submit","event":"queue","index":1,"phase":"begin",
 "submitCount":1,"commandBuffers":1,"waitSemaphores":1,"signalSemaphores":1}
```

### `present` / `frame`

```json
{"cat":"present","event":"frame","index":1,"swapchains":1,"result":"SUCCESS"}
```

### `swapchain` / `create`

```json
{"cat":"swapchain","event":"create","format":"VK_FORMAT_B8G8R8A8_SRGB",
 "colorSpace":"SRGB_NONLINEAR","extent":{"width":1920,"height":1080},
 "imageArrayLayers":1,"imageUsage":["COLOR_ATTACHMENT"],
 "imageSharingMode":"EXCLUSIVE","preTransform":1,"compositeAlpha":1,
 "presentMode":"FIFO","clipped":true,"result":"SUCCESS"}
```

### `memory` / `allocate`

```json
{"cat":"memory","event":"allocate","size":67108864,"memoryTypeIndex":0,
 "result":"SUCCESS"}
```

### `quirk` / `config` and `apply` (M1)

```json
{"cat":"quirk","event":"config","clampLimits":true,"memoryBudget":true,
 "maskBda":false,"presentModeSet":false,"presentMode":2}
{"cat":"quirk","event":"apply","quirk":"clamp-limits",
 "changes":["maxPerStageDescriptorSampledImages: 4294967295 -> 65535"]}
{"cat":"quirk","event":"apply","quirk":"memory-budget",
 "extension":"VK_EXT_memory_budget","heaps":1}
```

### `quirk` / M2 diagnostics

```json
{"cat":"quirk","event":"config","surfaceFormatSet":true,
 "surfaceFormat":"VK_FORMAT_R8G8B8A8_UNORM","surfaceFormatHide":true,
 "shaderSwizzleSet":true,"shaderSwizzle":"bgra","shaderSwizzleAll":false,
 "maskExtensions":1,"dumpFrame":300,"dumpFrames":[300],"logViews":true,
 "logBindings":true,"forceCullNone":false,"forceWireframe":false,
 "forceOpaque":false,"forceFrontFace":0,"forceNoStencil":false,
 "forceDepthAlways":false,"logDescriptors":false,"logIndirectArgs":true}
{"cat":"quirk","event":"apply","quirk":"surface-format",
 "requested":"VK_FORMAT_R8G8B8A8_UNORM","hideOthers":true,
 "reportedBefore":2,"reportedAfter":2,"replacedUndefined":false}
{"cat":"quirk","event":"apply","quirk":"mask-extensions",
 "masked":["VK_KHR_synchronization2"],"reportedBefore":141,"reportedAfter":140}
{"cat":"quirk","event":"shader-swizzle","hash":"0x06338e06016127a6",
 "presentLike":true,"codeSizeBefore":3400,"codeSizeAfter":3472}
{"cat":"dump","event":"frame","frame":300,"path":".../frame-300.ppm",
 "format":"VK_FORMAT_B8G8R8A8_UNORM","width":800,"height":600,
 "avgR":16,"avgG":80,"avgB":16,"greenHeavy":true,"written":true}
{"cat":"dump","event":"failed","frame":300,"reason":"swapchain-not-registered"}
```

`dump`/`failed` is emitted on every failure branch of the frame dump
(registration, format, usage, memory type, command setup), so a broken
dump is diagnosable from the JSONL alone. The queue family used by the
dump is logged in both `begin` and success/failure records; M3.2 tracks
the family that actually owns the present queue through
`vkGetDeviceQueue`/`vkGetDeviceQueue2` instead of guessing.
`reason` values include `swapchain-not-registered`,
`unsupported-format:<fmt>`, `missing-transfer-src-usage`,
`image-index-out-of-range`, `zero-extent`, `device-functions-unavailable`,
`queue-wait-idle-failed`, `create-buffer-failed`,
`no-host-visible-coherent-memory-type`, `allocate-memory-failed`,
`create-command-pool-failed:<result>:family<n>`,
`allocate-command-buffer-failed:<result>`, `create-fence-failed:<result>`,
`begin-command-buffer-failed:<result>`, `end-command-buffer-failed:<result>`,
`queue-submit-failed:<result>`, `fence-wait-failed:<result>` and
`map-memory-failed:<result>`.

M3.3 safety: when `vkWaitForFences` times out after submit, the fence,
command pool, buffer and memory are **not** destroyed (the GPU may still be
reading them) and all later dump triggers are skipped for the rest of the
process with a `DUMP ... leaked ... further dumps disabled` warning. The
submit no longer blocks the present thread indefinitely. `queueFamily` in
the failure record is the family actually used for the command pool, not
the unresolved present-queue lookup.

### `view` / `create` (M3.2)

```json
{"cat":"view","event":"create","image":"0x00000000...",
 "imageFormat":"VK_FORMAT_G8_B8R8_2PLANE_420_UNORM",
 "viewFormat":"VK_FORMAT_G8_B8R8_2PLANE_420_UNORM",
 "viewType":1,"aspect":["PLANE_0"],"baseMip":0,"levelCount":1,
 "baseLayer":0,"layerCount":1,"components":[0,0,0,0],
 "result":"SUCCESS"}
```

`imageFormat` comes from the `vkCreateImage` registry. A video plane view
shows `aspect:["PLANE_1"]`; this is the direct evidence for the NV12 green
hypothesis. Disable with `PVRMINE_LOG_VIEWS=0`.

### `pipeline` / `create` and `draw` / `summary` (M3)

```json
{"cat":"pipeline","event":"create","pipeline":"0x00005555...",
 "bindPoint":"GRAPHICS","stages":{"vertex":"0x...","fragment":"0x..."},
 "result":"SUCCESS","topology":3,"primitiveRestart":false,
 "polygonMode":0,"cullMode":2,"frontFace":1,"depthClamp":false,
 "rasterizerDiscard":false,"samples":1,"alphaToCoverage":false,
 "alphaToOne":false,"depthTest":true,"depthWrite":true,"depthCompareOp":3,
 "stencilTest":false,"depthBoundsTest":false,"colorAttachments":1,
 "logicOp":false,"blendAttachments":[false],"colorWriteMasks":[15],
 "srcColorBlend":1,"dstColorBlend":0,"srcAlphaBlend":1,"dstAlphaBlend":0,
 "vertexBindings":1,"vertexAttributes":3,
 "vertexBindingInfo":[{"binding":0,"stride":32,"rate":0}],"subpass":0,
 "patched":false,"renderPass":"0x...","dynamicRendering":true,
 "renderingColorFormats":["VK_FORMAT_B8G8R8A8_UNORM"],
 "renderingDepthFormat":"VK_FORMAT_D24_UNORM_S8_UINT",
 "renderingStencilFormat":"VK_FORMAT_D24_UNORM_S8_UINT",
 "stencilFrontFailOp":0,"stencilFrontPassOp":0,"stencilFrontDepthFailOp":0,
 "stencilFrontCompareOp":7,"stencilFrontCompareMask":255,
 "stencilFrontWriteMask":255,"stencilFrontReference":0,
 "minDepthBounds":0.0,"maxDepthBounds":1.0,"sampleShading":false,
 "colorBlendOp":0,"alphaBlendOp":0,
 "vertexAttributeInfo":[{"location":0,"binding":0,
   "format":"VK_FORMAT_R32G32B32_SFLOAT","offset":0}],
 "dynamicStates":[0,1,2]}
{"cat":"draw","event":"summary","pipeline":"0x00005555...","bindPoint":"GRAPHICS",
 "stages":{"vertex":"0x...","fragment":"0x..."},
 "draws":12,"indexedDraws":34,"vertices":1024,"indices":4096,"dispatches":0,
 "lastVertexCount":0,"lastIndexCount":120,"lastInstanceCount":1,
 "lastFirstInstance":0,"lastFirstVertex":0,"lastFirstIndex":0,
 "lastVertexOffset":0,"lastIndirectCount":0,"lastVertexBindings":2,
 "lastVertexFirstOffset":0,"lastVertexBuffer0":"0x...",
 "lastIndexBound":true,"lastIndexOffset":0,
 "lastIndexType":0,"lastPushSize":128,"lastSets":["0x..."],
 "indirectArgsKnown":true,"lastIndirectIndexCount":3456,
 "lastIndirectInstanceCount":1,"lastIndirectFirstIndex":0,
 "lastIndirectVertexOffset":0,"lastIndirectFirstInstance":0,
 "lastIndirectCountValue":1,"lastIndirectCountValueKnown":true}
{"cat":"draw","event":"indirect-args","pipeline":"0x...","indexed":true,
 "buffer":"0x...","offset":0,"drawCount":1,"stride":20,"maxDrawCount":1,
 "hostVisible":true,"hostCoherent":true,"argsReadable":true,
 "countValueKnown":true,"countValue":1,
 "args":[{"indexCount":3456,"instanceCount":1,"firstIndex":0,
   "vertexOffset":0,"firstInstance":0}]}
{"cat":"descriptor","event":"update","set":"0x...","binding":0,
 "arrayElement":0,"type":100,"imageView":"0x...",
 "viewFormat":"VK_FORMAT_BC7_UNORM_SRGB","sampler":"0x0",
 "imageLayout":5}
```

`pipeline`/`create` records every pipeline with the SPIR-V hashes of its
stages (looked up from the module registry) plus the inherited render
state: primitive topology, polygon mode, cull mode, front face,
depth/stencil test and compare, per-attachment blend enable/write mask,
sample count and the vertex input bindings. M3.3 logs the **effective**
create info after `PVRMINE_FORCE_*` patching (`patched:true`), plus the
stencil front/back operations, depth bounds, dynamic-rendering attachment
formats and the dynamic-state list, so an A/B run no longer reports the
application's unpatched `cullMode`/blend values.

`draw`/`summary` is flushed once per present with the per-pipeline
draw/index/dispatch counters accumulated since the previous present, plus
the last draw parameters (first vertex/index, vertex offset, indirect
count), the bound vertex/index buffers and the push-constant size and
descriptor sets. A pipeline whose create result is `FAILED` never draws —
that is the first thing to check for a missing object.

M3.3 also tracks `vkCmdBindVertexBuffers2`/`EXT` and
`vkCmdDraw*IndirectCount`, so `lastVertexBindings` and
`lastIndirectCount` are populated for modern DXVK code paths. When the
indirect buffer lives in host-visible coherent memory, the arguments are
read back and the first rows are attached (`indirectArgsKnown`,
`lastIndirectIndexCount`, `lastIndirectInstanceCount`,
`lastIndirectCountValue`). A zero `indexCount`/`instanceCount` or a zero
`countValue` is direct evidence of an empty GPU-side draw. Unknown is
logged as `indirectArgsKnown:false` rather than silently omitted.
`draw`/`indirect-args` is emitted for the first four probes per pipeline;
disable with `PVRMINE_LOG_INDIRECT_ARGS=0`.

`descriptor`/`update` is emitted only with
`PVRMINE_LOG_DESCRIPTORS=1` and records the sampled-image view format for
each descriptor write, which is how a wrong/black/green texture binding
becomes visible.

### `sampler` / `ycbcr-create` (M3)

```json
{"cat":"sampler","event":"ycbcr-create","format":"VK_FORMAT_G8_B8R8_2PLANE_420_UNORM",
 "ycbcrModel":0,"ycbcrRange":0,"componentR":0,"componentG":1,"componentB":2,
 "componentA":3,"xChromaOffset":1,"yChromaOffset":1,"chromaFilter":0,
 "forceExplicitReconstruction":false}
```

Emitted only when a sampler is created with a
`VkSamplerYcbcrConversionCreateInfo` in its pNext chain.

## Environment controls

| Variable | Default | Notes |
|---|---|---|
| `PVRMINE_DISABLE` | `0` | `1` disables hooks, quirks and writing. |
| `PVRMINE_LOG_IMAGES` | `1` | Set `0` for long capture sessions. |
| `PVRMINE_LOG_SHADERS` | `1` | Set `0` to skip `.spv` dumps. |
| `PVRMINE_LOG_BARRIERS` | `1` | Set `0` for minimum overhead. |
| `PVRMINE_LOG_DIR` | `$HOME/pvrmine` | Must be writable by the container. |
| `PVRMINE_REAL_VULKAN` | auto | Proxy only. |
| `PVRMINE_CLAMP_LIMITS` | `1` | M1: sane descriptor/allocation limits. |
| `PVRMINE_MEMORY_BUDGET` | `1` | M1: synthesize `VK_EXT_memory_budget`. |
| `PVRMINE_MASK_BDA` | `0` | M1: report `bufferDeviceAddress=false`. |
| `PVRMINE_PRESENT_MODE` | unset | M1: `fifo`, `immediate` or `mailbox`. |
| `PVRMINE_SURFACE_FORMAT` | unset | M2: preferred surface format; hides 8-bit competitors. |
| `PVRMINE_SURFACE_FORMAT_HIDE` | `1` | M2: `0` only reorders the format list. |
| `PVRMINE_SHADER_SWIZZLE` | unset | M2: fragment output swizzle such as `bgra`. |
| `PVRMINE_SWIZZLE_HASH` | `0` | M2: restrict the swizzle to one shader hash. |
| `PVRMINE_SWIZZLE_ALL` | `0` | M2: also patch non-present fragment outputs. |
| `PVRMINE_MASK_EXT` | unset | M2: comma-separated device extensions to hide. |
| `PVRMINE_DUMP_FRAME` | `0` | M2: dump presented frame N to `frame-N.ppm`. |
| `PVRMINE_DUMP_FRAMES` | unset | M3.2: comma-separated dump list (`300,1200,2400`). |
| `PVRMINE_DUMP_ADD_TRANSFER` | `1` | M2: add `TRANSFER_SRC` usage for the dump. |
| `PVRMINE_LOG_PIPELINES` | `1` | M3: log pipeline creation with stage shader hashes and state. |
| `PVRMINE_LOG_DRAWS` | `1` | M3: aggregate draw counters per pipeline, flushed on present. |
| `PVRMINE_LOG_VIEWS` | `1` | M3.2: log image-view format/aspect (`PLANE_1` for NV12 chroma). |
| `PVRMINE_LOG_BINDINGS` | `1` | M3.2: track vertex/index buffer bindings for draws. |
| `PVRMINE_MASK_FEATURES` | unset | M3: comma-separated feature field names to hide, e.g. `shaderDrawParameters,shaderClipDistance`. |
| `PVRMINE_FORCE_CULL_NONE` | `0` | M3.2: force `VK_CULL_MODE_NONE`. |
| `PVRMINE_FORCE_WIREFRAME` | `0` | M3.2: force `VK_POLYGON_MODE_LINE`. |
| `PVRMINE_FORCE_OPAQUE` | `0` | M3.2: disable blending. |
| `PVRMINE_FORCE_FRONT_FACE` | unset | M3.2: `cw` or `ccw`. |
| `PVRMINE_FORCE_NO_STENCIL` | `0` | M3.3: force `stencilTestEnable=false`. |
| `PVRMINE_FORCE_DEPTH_ALWAYS` | `0` | M3.3: depth test on, compare `ALWAYS` (tests depth loss). |
| `PVRMINE_LOG_DESCRIPTORS` | `0` | M3.3: log sampled-image descriptor writes (`descriptor/update`). |
| `PVRMINE_LOG_INDIRECT_ARGS` | `1` | M3.3: read host-visible indirect args (`draw/indirect-args`). |

## Size expectations

A shader-heavy D3D11 title can create thousands of images and hundreds of
unique shader modules. Disable image/barrier logging for long sessions; keep
the baseline and shader records.
