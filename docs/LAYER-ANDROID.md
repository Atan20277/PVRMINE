# Vulkan layer on Android (debuggable apps only)

`libVkLayer_pvrmine.so` is a standard Khronos loader layer. Android does not
use JSON manifests; the loader `dlopen()`s the library directly from its layer
search paths.

## Loader behaviour (Android 11+)

The loader looks for `libVkLayer_*.so` in:

```
/data/local/debug/vulkan
/system/lib64
/vendor/lib64
```

Enabling:

```bash
# global (all apps)
adb shell setprop debug.vulkan.layers VK_LAYER_PVRMINE_interceptor

# per app (Android 11+)
adb shell settings put global enable_gpu_debug_layers 1
adb shell settings put global gpu_debug_app com.example.game
adb shell settings put global gpu_debug_layers VK_LAYER_PVRMINE_interceptor
```

However, external layers are only loaded for:

- debuggable apps, or
- userdebug/eng builds, or
- apps that declare

  ```xml
  <meta-data
      android:name="com.android.graphics.injectLayers.enable"
      android:value="true" />
  ```

  and target API 30+.

Winlator Ludashi is not debuggable, so the layer path generally does not work
there. Use the proxy instead: [INSTALL-PROXY.md](INSTALL-PROXY.md).

## Pushing the layer

```bash
adb push libVkLayer_pvrmine.so /data/local/tmp/
adb shell su -c 'mkdir -p /data/local/debug/vulkan && cp /data/local/tmp/libVkLayer_pvrmine.so /data/local/debug/vulkan/'
```

Without root, the layer only works in an app whose process can see the library
and whose debuggable/injectLayers condition is satisfied. For a debug build of
a test app, `adb shell run-as <package>` can place files in the app's private
dir, but the loader does not search there; prefer the proxy.

## Verifying

```bash
adb logcat -s PVRMINE
```

Expected:

```
PVRMINE layer loaded name=VK_LAYER_PVRMINE_interceptor version=0.2.0
PVRMINE loaded component=layer ...
```

The marker file is written to `$PVRMINE_LOG_DIR/pvrmine-loaded.txt` with
`component=layer`.

## Layer name

The layer reports itself as `VK_LAYER_PVRMINE_interceptor` through
`vkNegotiateLoaderLayerInterfaceVersion`; there is no JSON manifest to edit.
If the loader asks for a different name, either set the property to the name
reported by `vkEnumerateInstanceLayerProperties` (the layer does not override
that call) or use the proxy.

## Limitations of M0

The layer does not implement `vkEnumerateInstanceLayerProperties` itself. The
Android loader's introspection still loads it by file name, but the global
`debug.vulkan.layers` property matches by name, so the exact string matters.
M1 will add an explicit layer manifest/property shim if real-device tests show
the loader requiring it.
