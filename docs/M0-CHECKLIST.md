# M0 checklist

## CI

- [ ] `build.yml` green on `main`
- [ ] artifact contains `libVkLayer_pvrmine.so` and `libvulkan_pvrmine.so`
- [ ] both are `arm64-v8a` and every `PT_LOAD` is aligned `0x4000`
- [ ] layer exports `vkNegotiateLoaderLayerInterfaceVersion`
- [ ] proxy exports `vkCreateInstance`, `vk_icdGetInstanceProcAddr`,
      `vkCmdPipelineBarrier2KHR`
- [ ] host tests pass

## Proxy on BXM-8-256

- [ ] `libvulkan.so` backed up and replaced without breaking the container
- [ ] banner `PVRMINE loaded component=proxy-loader|proxy-icd`
- [ ] `pvrmine-loaded.txt` exists
- [ ] `pvrmine-baseline-*.json` contains `PowerVR` / BXM in `deviceName`
- [ ] baseline has limits, features, extensions, memory, format matrix
- [ ] `PVRMINE_DISABLE=1` restores original behaviour
- [ ] `uninstall-proxy.sh` restores the original and the game still launches

## Layer on a debuggable test app

- [ ] banner `PVRMINE loaded component=layer`
- [ ] same baseline output as the proxy
- [ ] no behaviour change

## Vortek recon

- [ ] know whether the container library is loader, ICD or wrapper
- [ ] know the exact path and SONAME Wine uses
- [ ] record Winlator/Ludashi, DXVK, game and D3D API
- [ ] `docs/VORTEX-RECON.md` template filled in

## Evidence

- [ ] at least one image with `supported:false` or a shader with `issues`
      (or a documented "all supported" baseline)
- [ ] report generated with `tools/analyze.py`
- [ ] crash session has a submit `begin` without `end`, if a crash was
      reproduced with logging enabled
