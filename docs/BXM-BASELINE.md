# Reading the BXM-8-256 baseline

`vkCreateDevice` triggers one baseline document per physical device. It is the
"ceiling" of the PowerVR driver as exposed through Vortek. Compare what DXVK
asks for against this document instead of guessing.

## Identity

Always check:

- `deviceName` — expect something containing `PowerVR` / `BXM-8-256`
- `vendorID` — Imagination is `0x1010`
- `deviceID`, `apiVersion`, `driverVersion` and `driverVersionHex`
- `driverVersionText` — the `VK_VERSION` decode; driver strings on PowerVR are
  not always standard, so keep the raw hex

Record the Vortek/DXVK version next to this; the same GPU can behave
differently with another container build.

## Limits that commonly break DXVK

| Limit | Why it matters |
|---|---|
| `maxStorageBufferRange` | DXVK storage buffers larger than this need splitting. |
| `maxUniformBufferRange` | Large constant buffers / UBO arrays. |
| `maxMemoryAllocationSize` | Single `vkAllocateMemory` above this fails outright. |
| `maxMemoryAllocationCount` | Many small allocations (D3D9) can exhaust it. |
| `maxPerStageDescriptorSampledImages` / `StorageImages` | Descriptor pool/layout creation. |
| `maxPerStageResources` | Combined stage resource count. |
| `maxColorAttachments`, `maxFramebufferWidth/Height` | Large render targets. |
| `maxImageDimension2D`, `maxImageArrayLayers` | Texture arrays / cube maps. |
| `maxComputeSharedMemorySize`, `maxComputeWorkGroupInvocations` | Compute-based effects. |
| `framebufferColorSampleCounts` | MSAA 4x/8x selection and resolve. |

## Features that map to visual bugs

| Feature false | Likely symptom |
|---|---|
| `textureCompressionBC` | BC1/2/3 textures render as noise or wrong colors. |
| `textureCompressionETC2` / `ASTC_LDR` | Fallback texture paths; check what DXVK picks. |
| `shaderInt64` / `shaderFloat64` | Shader module creation or pipeline creation fails. |
| `shaderInt16` / `shaderInt8` | Quantized shaders fail; DXVK must lower precision. |
| `shaderStorageImageReadWithoutFormat` / `WriteWithoutFormat` | Typeless storage image views fail. |
| `shaderStorageImageExtendedFormats` | R32/R16 storage image formats. |
| `shaderImageGatherExtended` | Gather with offsets in shaders. |
| `geometryShader` / `tessellationShader` | D3D11 features unavailable; pipeline fallback needed. |
| `dualSrcBlend`, `logicOp` | Blending differences (green/purple overlays). |
| `depthClamp`, `fillModeNonSolid`, `wideLines` | D3D state translation. |
| `synchronization2` / `timelineSemaphore` | DXVK's preferred sync path. |
| `dynamicRendering` | Render-pass-less path. |
| `descriptorIndexing` | Bindless-style DXVK paths. |
| `bufferDeviceAddress` | Some DXVK versions probe it for optimization. |

`features2` is populated from `vkGetPhysicalDeviceVulkan11/12/13Features` when
the driver advertises Vulkan 1.1+.

## Format matrix

`formatSupport[]` contains one entry per PowerVR/DXVK watchlist pair:

- `optimalFeatures`, `linearFeatures`, `bufferFeatures` from
  `vkGetPhysicalDeviceFormatProperties`
- `imageSupported` from `vkGetPhysicalDeviceImageFormatProperties2`
- `sampleCounts`, `maxExtent`, `maxResourceSize` when supported

The watchlist covers the usual D3D mappings:

| VkFormat | D3D |
|---|---|
| `B8G8R8A8_UNORM/SRGB` | backbuffer / UI |
| `R8G8B8A8_UNORM/SRGB` | general color |
| `A2B10G10R10_UNORM_PACK32` | 10-bit color |
| `R16G16B16A16_SFLOAT` | HDR / intermediate |
| `R32G32B32A32_SFLOAT`, `R32_SFLOAT` | storage images |
| `D24_UNORM_S8_UINT`, `D32_SFLOAT`, `D32_SFLOAT_S8_UINT` | depth/stencil |
| `BC1/BC2/BC3/BC7` | compressed textures |

If `imageSupported` is false for a depth format or a BC format that DXVK
created, the report lists it as a suspect. That is evidence tied to a real
driver query, not a guess.

## Green / corrupt color checklist

1. Check `swapchain` events: format, color space, present mode, and result.
2. Check sRGB format entries (`B8G8R8A8_SRGB`, `R8G8B8A8_SRGB`) and whether
   `COLOR_ATTACHMENT` is supported.
3. Check `MUTABLE_FORMAT` / view-format compatibility in the image events; a
   green screen often means a UNORM/sRGB view mismatch or an unsupported
   format reinterpretation.
4. Check whether D3D9 BC textures map to unsupported BC formats (the baseline
   shows `textureCompressionBC`).
5. Check MSAA sample counts and `vkCmdResolveImage`-adjacent barriers.

## Crash checklist

1. Look for `cat=submit`, `phase=begin` with no matching `phase=end`.
2. Record the submit index, command buffer count, wait/signal semaphores.
3. Correlate with the last sampled barriers and the newest shader/pipeline
   events (M3 adds pipeline creation records).
4. Compare with `PVRMINE_DISABLE=1`: if the crash persists without PVRMINE, it
   is not caused by the instrumentation.

Known external data points (from ATAN-CRAFT documentation): PowerVR Rogue
GE8320 with driver 1.15 / 24.2 SIGSEGV inside `vkQueueSubmit` on the first
submission; GE8320 driver 1.13 renders terrain in patches with broken water;
GE8300 takes about 40 seconds to build pipelines. BXM-8-256 is Vulkan-capable
but its exact limits are what this baseline is meant to discover.
