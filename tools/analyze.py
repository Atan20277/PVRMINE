#!/usr/bin/env python3
"""Turn PVRMINE JSONL + baseline JSON into a Markdown report.

Usage:
    python3 analyze.py <log-dir> [-o report.md]

Reads:
    pvrmine-baseline-*.json
    pvrmine-*.jsonl
    spv/*.spv (referenced by shader events only)

No third-party packages are required.
"""

from __future__ import annotations

import argparse
import json
import sys
from collections import Counter, defaultdict
from pathlib import Path


D3D_FORMATS = {
    "VK_FORMAT_B8G8R8A8_UNORM": "D3D BGRA8 / D3DFMT_A8R8G8B8",
    "VK_FORMAT_B8G8R8A8_SRGB": "D3D BGRA8 sRGB",
    "VK_FORMAT_R8G8B8A8_UNORM": "D3D RGBA8",
    "VK_FORMAT_R8G8B8A8_SRGB": "D3D RGBA8 sRGB",
    "VK_FORMAT_A2B10G10R10_UNORM_PACK32": "D3D R10G10B10A2",
    "VK_FORMAT_R16G16B16A16_SFLOAT": "D3D RGBA16F",
    "VK_FORMAT_R32G32B32A32_SFLOAT": "D3D RGBA32F",
    "VK_FORMAT_R32_SFLOAT": "D3D R32F",
    "VK_FORMAT_D24_UNORM_S8_UINT": "D3D D24S8",
    "VK_FORMAT_D32_SFLOAT": "D3D D32F",
    "VK_FORMAT_D32_SFLOAT_S8_UINT": "D3D D32FS8",
    "VK_FORMAT_BC1_RGBA_UNORM_BLOCK": "D3D BC1",
    "VK_FORMAT_BC1_RGBA_SRGB_BLOCK": "D3D BC1 sRGB",
    "VK_FORMAT_BC2_UNORM_BLOCK": "D3D BC2",
    "VK_FORMAT_BC3_UNORM_BLOCK": "D3D BC3",
    "VK_FORMAT_BC3_SRGB_BLOCK": "D3D BC3 sRGB",
    "VK_FORMAT_BC7_UNORM_BLOCK": "D3D BC7",
    "VK_FORMAT_B10G11R11_UFLOAT_PACK32": "HDR R11G11B10",
    "VK_FORMAT_122": "HDR R11G11B10",
    "VK_FORMAT_G8_B8R8_2PLANE_420_UNORM": "NV12 video plane (2-plane 4:2:0)",
    "VK_FORMAT_1000156003": "NV12 video plane (alias id)",
    "VK_FORMAT_R8_UNORM": "R8",
    "VK_FORMAT_R16_SFLOAT": "R16F",
    "VK_FORMAT_R16G16_UNORM": "R16G16",
    "VK_FORMAT_R32_UINT": "R32_UINT",
}


def load_jsonl(paths):
    events = []
    for path in paths:
        with path.open("r", encoding="utf-8", errors="replace") as fh:
            for line in fh:
                line = line.strip()
                if not line:
                    continue
                try:
                    events.append(json.loads(line))
                except json.JSONDecodeError:
                    continue
    return events


def load_baseline(paths):
    for path in paths:
        try:
            with path.open("r", encoding="utf-8") as fh:
                data = json.load(fh)
        except (OSError, json.JSONDecodeError):
            continue
        if data.get("kind") == "baseline":
            return data, path
    return None, None


def fmt_bool(value):
    return "yes" if value else "**no**"


def section_device(base):
    if not base:
        return ["## Device baseline", "", "_No baseline JSON found._", ""]
    device = base.get("device", {})
    limits = base.get("limits", {})
    feats = base.get("features", {})
    f2 = base.get("features2", {})
    lines = [
        "## Device baseline",
        "",
        f"- **Device:** `{device.get('deviceName', '?')}`",
        f"- Vendor / device: `0x{device.get('vendorID', 0):04x}` / `0x{device.get('deviceID', 0):04x}`",
        f"- API: `{device.get('apiVersionText', '?')}`",
        f"- Driver: `{device.get('driverVersionText', '?')}` (`{device.get('driverVersionHex', '?')}`)",
        f"- maxStorageBufferRange: `{limits.get('maxStorageBufferRange', '?')}`",
        f"- maxUniformBufferRange: `{limits.get('maxUniformBufferRange', '?')}`",
        f"- maxMemoryAllocationSize: `{device.get('maxMemoryAllocationSize', '?')}`",
        f"- sampled images/stage: `{limits.get('maxPerStageDescriptorSampledImages', '?')}`",
        f"- storage images/stage: `{limits.get('maxPerStageDescriptorStorageImages', '?')}`",
        f"- color attachments: `{limits.get('maxColorAttachments', '?')}`",
        "",
        "Feature gates most relevant to DXVK:",
        "",
        "| Feature | Supported |",
        "|---|---|",
    ]
    for key in (
        "textureCompressionBC",
        "shaderInt64",
        "shaderFloat64",
        "shaderInt16",
        "shaderStorageImageReadWithoutFormat",
        "shaderStorageImageWriteWithoutFormat",
        "geometryShader",
        "tessellationShader",
        "dualSrcBlend",
        "logicOp",
        "depthClamp",
        "fillModeNonSolid",
    ):
        lines.append(f"| {key} | {fmt_bool(feats.get(key))} |")
    for key in (
        "synchronization2",
        "dynamicRendering",
        "timelineSemaphore",
        "bufferDeviceAddress",
        "descriptorIndexing",
        "shaderInt8",
        "shaderFloat16",
        "storageBuffer8BitAccess",
    ):
        if key in f2:
            lines.append(f"| {key} (1.1+) | {fmt_bool(f2.get(key))} |")
    lines.append("")
    return lines


def section_formats(base):
    lines = ["## Format matrix (DXVK / D3D)", ""]
    if not base:
        return lines + ["_No baseline JSON found._", ""]
    probes = base.get("formatSupport", [])
    bad = [p for p in probes if not p.get("imageSupported")]
    lines.append(f"Queried {len(probes)} format/usage pairs; **{len(bad)} unsupported**.")
    lines.append("")
    if bad:
        lines += [
            "| VkFormat | DXVK use | Usage | Query result |",
            "|---|---|---|---|",
        ]
        for probe in bad:
            lines.append(
                f"| `{probe.get('format')}` | {probe.get('dxvkUse')} | {probe.get('usage')} | "
                f"**unsupported** |"
            )
        lines.append("")
    suspects = []
    for probe in probes:
        name = probe.get("format", "")
        if name == "VK_FORMAT_D24_UNORM_S8_UINT" and not probe.get("imageSupported"):
            suspects.append(
                "D24S8 depth-stencil is not usable with the requested usage. DXVK/D3D9 "
                "commonly falls back to D32S8 or emulates it; this can explain broken "
                "depth and green/purple full-screen output."
            )
        if name.startswith("VK_FORMAT_BC") and not probe.get("imageSupported"):
            suspects.append(
                f"{name} is not sampled. D3D9/11 titles with BC textures will show "
                "wrong colors or missing textures."
            )
        if name in ("VK_FORMAT_B8G8R8A8_SRGB", "VK_FORMAT_R8G8B8A8_SRGB") and not probe.get(
            "imageSupported"
        ):
            suspects.append(
                f"{name} is not a color attachment. sRGB swapchain/backbuffer fallback "
                "usually shows as washed-out or green-tinted output."
            )
    if suspects:
        lines += ["### Suspect formats", ""]
        for item in dict.fromkeys(suspects):
            lines.append(f"- {item}")
        lines.append("")
    return lines


def section_images(events):
    images = [e for e in events if e.get("cat") == "image"]
    bad = [e for e in images if not e.get("supported", True)]
    lines = ["## Images created", ""]
    if not images:
        lines += ["_No image events captured._", ""]
        return lines
    by_format = Counter(e.get("format", "?") for e in images)
    lines.append(f"Captured **{len(images)}** image creations; **{len(bad)}** failed the capability query.")
    lines.append("")
    lines.append("| VkFormat | Count | D3D equivalent |")
    lines.append("|---|---:|---|")
    for name, count in by_format.most_common(20):
        lines.append(f"| `{name}` | {count} | {D3D_FORMATS.get(name, '-')} |")
    lines.append("")
    if bad:
        lines += ["### Unsupported image creations", ""]
        lines += ["| Format | Type | Usage | Extent | Samples |", "|---|---|---|---|---|"]
        for e in bad[:50]:
            extent = e.get("extent", [0, 0, 0])
            lines.append(
                f"| `{e.get('format')}` | {e.get('imageType')} | {', '.join(e.get('usage', []))} | "
                f"{extent[0]}x{extent[1]}x{extent[2]} | {e.get('samples')} |"
            )
        if len(bad) > 50:
            lines.append(f"| ... | | | | {len(bad) - 50} more |")
        lines.append("")
    return lines


def section_shaders(events):
    shaders = {e.get("hash"): e for e in events if e.get("cat") == "shader"}
    lines = ["## Shaders", ""]
    if not shaders:
        lines += ["_No shader events captured._", ""]
        return lines

    with_issues = [e for e in shaders.values() if e.get("issues")]
    lines.append(
        f"Unique SPIR-V modules: **{len(shaders)}**; with feature/device mismatches: "
        f"**{len(with_issues)}**."
    )
    lines.append("")
    caps = Counter()
    for event in shaders.values():
        for cap in event.get("capabilities", []):
            caps[cap] += 1
    if caps:
        lines.append(
            "Capabilities seen: "
            + ", ".join(f"`{name}` x{count}" for name, count in caps.most_common(15))
        )
        lines.append("")
    if with_issues:
        lines += ["### Shader issues", "", "| Module | Entry points | Issue |", "|---|---|---|"]
        for event in with_issues[:50]:
            entries = ", ".join(ep.get("name", "?") for ep in event.get("entryPoints", []))
            issues = "; ".join(event.get("issues", []))
            lines.append(f"| `{event.get('hash')}` | {entries} | {issues} |")
        lines.append("")
    return lines


def section_sync(events):
    submits = [e for e in events if e.get("cat") == "submit"]
    barriers = [e for e in events if e.get("cat") == "barrier"]
    presents = [e for e in events if e.get("cat") == "present"]
    lines = ["## Synchronization and crash correlation", ""]
    lines.append(f"- Queue submissions: **{len(submits) // 2 or len(submits)}**")
    lines.append(f"- Barrier records sampled: **{len(barriers)}**")
    lines.append(f"- Presents: **{len(presents)}**")
    starts = [e for e in submits if e.get("phase") == "begin"]
    ends = [e for e in submits if e.get("phase") == "end"]
    if starts and len(starts) > len(ends):
        last = starts[-1]
        lines += [
            "",
            "> **Crash candidate:** the last `vkQueueSubmit` began but never returned.",
            f"> submit index `{last.get('index')}`, `{last.get('commandBuffers')}` command buffers, "
            f"`{last.get('waitSemaphores')}` waits, `{last.get('signalSemaphores')}` signals.",
            "> This matches the known PowerVR symptom where the driver faults inside the first submit.",
        ]
    if barriers:
        lines += ["", "### Last sampled barriers", "", "| # | API | src/dst stage | image barriers |", "|---|---|---|---:|"]
        for event in barriers[-10:]:
            src = ",".join(event.get("srcStage", [])) or "-"
            dst = ",".join(event.get("dstStage", [])) or "-"
            lines.append(
                f"| {event.get('index')} | {event.get('api')} | {src} -> {dst} | "
                f"{event.get('imageBarriers', 0)} |"
            )
        lines.append("")
    return lines


def section_quirks(events):
    configs = [e for e in events if e.get("cat") == "quirk" and e.get("event") == "config"]
    applies = [e for e in events if e.get("cat") == "quirk" and e.get("event") == "apply"]
    if not configs and not applies:
        return []
    lines = ["## M1 quirks", ""]
    if configs:
        cfg = configs[-1]
        lines += [
            "| Quirk | Enabled |",
            "|---|---|",
            f"| clamp-limits | {fmt_bool(cfg.get('clampLimits'))} |",
            f"| memory-budget | {fmt_bool(cfg.get('memoryBudget'))} |",
            f"| mask-bda | {fmt_bool(cfg.get('maskBda'))} |",
            f"| present-mode override | {fmt_bool(cfg.get('presentModeSet'))} |",
            "",
        ]
    if applies:
        lines += ["### Applied", ""]
        for event in applies:
            quirk = event.get("quirk", "?")
            if quirk == "clamp-limits":
                changes = event.get("changes", [])
                lines.append(f"- **{quirk}**: {len(changes)} value(s) clamped")
                for change in changes[:12]:
                    lines.append(f"  - `{change}`")
            elif quirk == "memory-budget":
                lines.append(
                    f"- **{quirk}**: `{event.get('extension')}` for "
                    f"{event.get('heaps', 0)} heap(s)"
                )
            else:
                lines.append(f"- **{quirk}**")
        lines.append("")
    rewrites = [e for e in events if e.get("cat") == "swapchain" and e.get("presentModeRewritten")]
    if rewrites:
        lines += [
            "> **Present mode rewritten:** "
            + ", ".join(
                f"`{e.get('requestedPresentMode')}` -> `{e.get('presentMode')}`" for e in rewrites[-5:]
            ),
            "",
        ]
    return lines


def section_swapchains(events):
    swapchains = [e for e in events if e.get("cat") == "swapchain"]
    if not swapchains:
        return []
    lines = ["## Swapchain", "", "| Format | Color space | Present mode | Extent | Result |", "|---|---|---|---|---|"]
    for event in swapchains[-10:]:
        extent = event.get("extent", {})
        lines.append(
            f"| `{event.get('format')}` | {event.get('colorSpace')} | {event.get('presentMode')} | "
            f"{extent.get('width')}x{extent.get('height')} | {event.get('result')} |"
        )
    lines.append("")
    return lines


def build_report(log_dir):
    log_dir = Path(log_dir)
    baselines = sorted(log_dir.glob("pvrmine-baseline-*.json"))
    jsonl = sorted(log_dir.glob("pvrmine-*.jsonl"))
    base, base_path = load_baseline(baselines)
    events = load_jsonl(jsonl)

    lines = [
        "# PVRMINE report",
        "",
        f"- Log directory: `{log_dir}`",
        f"- Baseline: `{base_path.name if base_path else 'not found'}`",
        f"- JSONL files: {len(jsonl)} ({len(events)} events)",
        "",
    ]
    lines += section_device(base)
    lines += section_formats(base)
    lines += section_images(events)
    lines += section_shaders(events)
    lines += section_sync(events)
    lines += section_quirks(events)
    lines += section_swapchains(events)
    lines += [
        "## Next steps",
        "",
        "1. Reproduce once with `PVRMINE_DISABLE=0` and once with `PVRMINE_DISABLE=1`.",
        "2. Compare the unsupported format list with the game's symptom (green screen, "
        "corrupted UI, crash).",
        "3. Attach this report plus `pvrmine-*.jsonl` and the `.spv` files when reporting "
        "the BXM-8-256 quirk.",
        "",
    ]
    return "\n".join(lines)


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log_dir", help="directory containing PVRMINE logs")
    parser.add_argument("-o", "--output", help="write Markdown here instead of stdout")
    args = parser.parse_args(argv)

    if not Path(args.log_dir).is_dir():
        parser.error(f"not a directory: {args.log_dir}")

    report = build_report(args.log_dir)
    if args.output:
        Path(args.output).write_text(report, encoding="utf-8")
        print(f"wrote {args.output}")
    else:
        print(report)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
