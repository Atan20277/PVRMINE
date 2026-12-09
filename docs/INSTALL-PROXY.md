# Installing the PVRMINE proxy in Winlator Ludashi

Target: Redmi Note 14 5G (PowerVR BXM-8-256), non-root, Winlator Ludashi
container running DXVK/Wine. The app is not debuggable, so a normal Android
Vulkan layer cannot be injected. The proxy is the reliable path.

## 1. Get the files onto the device

From a release or CI artifact:

```
libvulkan_pvrmine.so
scripts/install-proxy.sh
scripts/uninstall-proxy.sh
```

Any location works (Download, shared storage, Termux home). Keep the scripts
executable or run them with `sh`.

## 2. Find the container library directory

It is the directory that contains the container's original `libvulkan.so`
(and usually `libvulkan.so.1`, `libGL.so`, `libEGL.so`). In Winlator/Ludashi
this lives inside the app's files or inside the extracted container rootfs.
Typical places to look:

```
/storage/emulated/0/Winlator/containers/<name>/
/storage/emulated/0/Download/Winlator/containers/<name>/
/data/data/com.winlator.../files/...
```

Use the container's file browser or a file manager. The directory must contain
a real ELF `libvulkan.so`.

## 3. Install

```bash
sh scripts/install-proxy.sh /path/to/container/lib
```

What the script does:

1. Verifies the proxy is a valid arm64 ELF.
2. Copies the original `libvulkan.so` to `libvulkan_real.so` (backup).
3. Copies `libvulkan_pvrmine.so` over `libvulkan.so`.
4. Writes `pvrmine-install-state.txt` (SHA-256s) and `pvrmine-env.sh`.
5. Creates `pvrmine-logs/`.

Options:

```bash
--dry-run           # show actions, touch nothing
--force             # reinstall over an existing backup
--name libvulkan.so # replace a different library name in the container
```

## 4. Set the environment in the container

Add these to the container's environment settings (Winlator → container →
Environment, or the equivalent Ludashi UI):

```
PVRMINE_REAL_VULKAN=/path/to/container/lib/libvulkan_real.so
PVRMINE_LOG_DIR=/path/to/container/lib/pvrmine-logs
PVRMINE_DISABLE=0
```

The script already wrote the exact lines to
`/path/to/container/lib/pvrmine-env.sh`.

Restart the container. Environment variables are read when the container
process starts.

## 5. Verify injection

```bash
adb logcat -d -s PVRMINE
```

Look for:

```
PVRMINE loaded component=proxy-loader version=0.2.0 dir=...
real Vulkan: path=.../libvulkan_real.so mode=loader
BXM baseline: device=PowerVR ...
```

Also check the marker file:

```
$PVRMINE_LOG_DIR/pvrmine-loaded.txt
```

If neither appears, the container is still using its own copy of libvulkan.
See Troubleshooting.

## 6. Run the game and collect evidence

1. Launch the game, wait for the symptom (green screen, corrupt colors, crash).
2. Collect:

   ```bash
   adb logcat -d -s PVRMINE > logcat.txt
   adb pull "$PVRMINE_LOG_DIR" pvrmine-logs
   ```

   If adb cannot read the container's private files, copy the directory out
   with the container's file manager.

3. Generate a report on a PC or in Termux:

   ```bash
   python3 scripts/analyze.py pvrmine-logs -o report.md
   ```

4. Keep `report.md`, `pvrmine-*.jsonl`, `pvrmine-baseline-*.json` and the
   `spv/` directory together.

## Alternative: LD_PRELOAD

If the container launches Wine through a shell you control:

```bash
export LD_PRELOAD=/path/libvulkan_pvrmine.so
export PVRMINE_REAL_VULKAN=/path/libvulkan_real.so
export PVRMINE_LOG_DIR=/path/pvrmine-logs
```

This avoids replacing the file but requires the launcher to preserve
`LD_PRELOAD` into the Wine process.

## Alternative: Vulkan layer (debuggable builds only)

Only use this for a debuggable test app, not for Winlator Ludashi:

```bash
adb push libVkLayer_pvrmine.so /data/local/tmp/
adb shell setprop debug.vulkan.layers VK_LAYER_PVRMINE_interceptor
```

On Android 11+ a non-debuggable app also needs
`com.android.graphics.injectLayers.enable` in its manifest or a userdebug/root
build. That is why the proxy is the primary path.

## Troubleshooting

| Symptom | Check |
|---|---|
| No `PVRMINE loaded` line | Did the container restart? Is `PVRMINE_REAL_VULKAN` set? Does `libvulkan.so` in the container have the same size as the proxy? |
| `no real Vulkan library found` | Set `PVRMINE_REAL_VULKAN` to the absolute path of the original `libvulkan.so` (renamed `libvulkan_real.so`). |
| Game crashes immediately | Run `uninstall-proxy.sh` to restore, confirm the game still works, then retry with `PVRMINE_DISABLE=1` to isolate. |
| Logs empty but banner present | `PVRMINE_LOG_DIR` may not be writable; logcat still contains the summary. |
| Wrong architecture | The device must be arm64-v8a; 32-bit Wine/Box64 processes cannot load a 64-bit proxy. |

## Rollback

```bash
sh scripts/uninstall-proxy.sh /path/to/container/lib
```

This restores the backup and validates its SHA-256 against the install state.
Add `--purge-logs` to delete captured data.
