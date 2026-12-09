# Vortek recon (M0)

The proxy must know what it is talking to. Vortek may be:

1. a **Vulkan loader** (`libvulkan.so` that enumerates ICDs), or
2. a **Vulkan ICD** (`libvulkan_vortek.so` loaded by the system loader), or
3. a **layer/wrapper** around one of the above.

The proxy auto-detects loader vs ICD by symbol presence, but M0 must record the
actual container layout so later milestones do not fight the wrong layer.

## Where to look

Find the container root and list its Vulkan-related files:

```bash
find /path/to/container -iname '*vulkan*' -o -iname '*vortek*'
```

Record:

- absolute path of the library Wine dlopens as `libvulkan.so`
- whether `libvulkan.so.1`, `libvulkan_vortek.so`, `libvulkan_real.so` exist
- container environment: `VK_ICD_FILENAMES`, `VK_DRIVER_FILES`,
  `VK_LOADER_DEBUG`, `LIBGL_ES`, `VORTEK_*`
- Winlator/Ludashi version, DXVK version, game and D3D API (D3D9 or D3D11)

## Identify the library type

On the device (Termux or `adb shell` with the relevant tools), or after copying
the files to a PC:

```bash
readelf -h libvulkan.so          # machine must be AArch64
readelf -d libvulkan.so          # NEEDED / SONAME
readelf -Ws libvulkan.so | grep -E 'vkGetInstanceProcAddr|vk_icdGetInstanceProcAddr|vkCreateInstance'
readelf -Ws libvulkan.so | grep -E 'vk_icdNegotiateLoaderICDInterfaceVersion'
```

Decision table:

| Symbols found | Meaning | Proxy mode |
|---|---|---|
| `vkGetInstanceProcAddr`, `vkCreateInstance`, no `vk_icd*` | Loader (or loader-like wrapper) | loader |
| `vk_icdGetInstanceProcAddr`, `vk_icdNegotiateLoaderICDInterfaceVersion` | ICD | icd |
| Both | Wrapper exporting both protocols | loader preferred; record it |
| Neither | Not a Vulkan entry library (wrong file) | stop and re-scan |

Also inspect dependencies:

```bash
readelf -d libvulkan.so | grep -E 'NEEDED|RPATH|RUNPATH'
ldd libvulkan.so
```

A loader usually depends on `libdl.so`, `liblog.so`, `libc.so`; an ICD often
depends on the GPU driver (`libGLESv2.so`, vendor libraries).

## How PVRMINE reports it

On load the proxy prints:

```
real Vulkan: path=<...> mode=loader|icd gipa=... icd_gipa=...
PVRMINE loaded component=proxy-loader|proxy-icd ...
```

`pvrmine-loaded.txt` records the component and the `PVRMINE_REAL_VULKAN` value.

If auto-detection is ambiguous, force the real library explicitly:

```bash
export PVRMINE_REAL_VULKAN=/absolute/path/to/original/libvulkan.so
```

## Vortek-specific checks

- Does Vortek enumerate a physical device named `PowerVR ...` or a generic
  name? The baseline JSON always captures `deviceName`, `vendorID`, `deviceID`
  and `driverVersion`; treat `deviceName` as authoritative only with the IDs.
- If Vortek is an ICD, the container must keep its ICD JSON and
  `VK_ICD_FILENAMES` pointing at it; replacing `libvulkan.so` does not replace
  the ICD.
- If Vortek is a loader, `PVRMINE_REAL_VULKAN` must point at the original
  `libvulkan.so`, and the ICD JSON must remain valid.
- Some Winlator builds dlopen `libvulkan.so.1` instead of `libvulkan.so`.
  In that case install with `--name libvulkan.so.1` or add the proxy to both
  names (install once per name).

## M0 record template

```
Device: Redmi Note 14 5G / Dimensity 7025 / PowerVR BXM-8-256
Android:
Winlator/Ludashi:
DXVK:
Game + API:
Container root:
libvulkan.so path:
libvulkan.so type: loader|icd|wrapper
Other vulkan files:
Env:
Proxy mode observed: proxy-loader|proxy-icd
Banner seen: yes/no
Baseline deviceName/ID/driver:
Notes:
```
