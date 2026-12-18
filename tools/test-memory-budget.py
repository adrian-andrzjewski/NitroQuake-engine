#!/usr/bin/env python3
"""Check the source-derived DOS memory budget and its runtime reporting path."""

from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


def read(path: str) -> str:
    return (ROOT / path).read_text(encoding="utf-8")


def require(condition: bool, message: str) -> None:
    if not condition:
        raise SystemExit(f"memory budget check failed: {message}")


host = read("src/core/host.c")
host_cmd = read("src/core/host_cmd.c")
server = read("src/server/sv_main.c")
zone = read("src/memory/zone.c")
zone_header = read("src/zone.h")
build_backend = read("tools/build-dos-experimental.ps1")
zone_asm = read("src/memory/zone_heapasm.s")
hunk_asm = read("src/memory/zone_hunknamedallocasm.s")
sys_dos = read("src/platform/dos/sys_dos.c")
video = read("src/video/vid_vga.c")
renderer = read("src/renderer/r_main.c")
native_frame = read("src/renderer/r_native_frame.c")
doc = read("docs/memory-budget.md")
runner = read("tools/run-tests.ps1")

require("#define MINIMUM_MEMORY\t\t\t0x550000" in host,
        "standard engine minimum must remain source-derived")
require("#define MINIMUM_MEMORY_LEVELPAK\t(MINIMUM_MEMORY + 0x100000)" in host,
        "registered-data minimum must remain one MiB above standard")
require("Engine memory block too small:" in host and
        'standard_quake ? "standard" : "registered-data"' in host,
        "minimum-memory failures must identify the required game-data path")
require('Cbuf_InsertText ("meminfo\\nexec quake.rc\\n")' in host,
        "startup must print the initial memory budget before quake.rc")
require('Cmd_AddCommand ("meminfo", Host_Meminfo_f)' in host_cmd and
        "Memory_ReportBudget ();" in host_cmd and
        "VID_ReportMemoryBudget ();" in host_cmd and
        "R_ReportMemoryBudget ();" in host_cmd,
        "meminfo must report each owning subsystem")
require('#if defined(BENCH486) || defined(MEMORY_ALLOCATION_TRACE)\nstatic void Host_Memtrace_f' in host_cmd and
        'Cmd_AddCommand ("memtrace", Host_Memtrace_f);' in host_cmd and
        "Memory_SetAllocationTrace (1);" in host_cmd,
        "allocation tracing must be an opt-in diagnostic command")
require("[switch]$MemoryAllocationTrace" in build_backend and
        "-DMEMORY_ALLOCATION_TRACE" in build_backend and
        "$manifest['memoryAllocationTraceBuild'] = $true" in build_backend and
        "-MemoryAllocationTrace requires -LocalOutputDirectoryName" in build_backend,
        "allocation tracing must have an isolated, identified build mode")
require("void Memory_SetAllocationTrace (int enabled);" in zone_header and
        'Memory_TraceFailure ("hunk-low", name' in zone and
        'Memory_TraceFailure ("hunk-high", name' in zone and
        'Memory_TraceFailure ("cache", "Cache_TryAlloc"' in zone and
        'Memory_TraceFailure ("zone", "Z_Malloc"' in zone and
        'fopen ("MEMTRACE.LOG", "w")' in zone and
        'fprintf (memory_trace_file, "MEMTRACE %s' in zone and
        "static int Memory_TraceZoneFreeBytes (void)" in zone,
        "map diagnostics must report hunk, cache, and zone allocation requests")
require('Memory_TraceStage ("spawn-before-world-model");' in server and
        'Memory_TraceStage ("spawn-after-world-model");' in server and
        'Memory_TraceStage ("spawn-before-entities");' in server and
        'Memory_TraceStage ("spawn-after-entities");' in server,
        "map diagnostics must bracket BSP and entity loading stages")
require("hunk_low_peak_used" in zone and "hunk_high_peak_used" in zone and
        "hunk_low_peak_used = 0;" in zone and "hunk_high_peak_used = 0;" in zone,
        "C hunk allocator must reset and update high-water marks")
require("memory_zone_size = zonesize;" in zone,
        "C memory initialization must retain the configured zone size")
require("hunk_low_peak_used" in zone_asm and
        "hunk_high_peak_used" in zone_asm and
        "C(memory_zone_size)" in zone_asm,
        "assembly Memory_Init must reset high-water marks and zone size")
require("C(hunk_low_peak_used)" in hunk_asm and
        "C(hunk_high_peak_used)" in hunk_asm,
        "assembly hunk allocators must update high-water marks")
sys_error = sys_dos.split("void Sys_Error", 1)[1].split(
    "int Sys_FileOpenRead", 1)[0]
error_write = sys_error.find('fprintf(stderr, "Error: %s\\n", string);')
shutdown = sys_error.find("Host_Shutdown();")
require(error_write >= 0 and shutdown >= 0 and error_write < shutdown,
        "fatal error text must be written before shutdown can fail")
require('Hunk_Alloc: failed on %i bytes; %i bytes available' in zone and
        'Hunk_Alloc: failed on %i bytes; %i bytes available' in hunk_asm and
        'Hunk_HighAlloc: failed on %i bytes; %i bytes available\\n' in zone and
        'Hunk_HighAlloc: failed on %i bytes; %i bytes available\\n' in hunk_asm,
        "C and assembly hunk failures must report requested and available bytes")
require("cache_bytes += entry->size;" in zone and
        "included in hunk gap" in zone,
        "live cache must be shown as a subset of the hunk gap")
require("VGA_zbuffersize" in video and "VGA_framebuffersize" in video and
        "VGA_video_hunkbytes" in video and "VGA_hunk_gap_after_setup" in video,
        "video diagnostics must use the allocated buffer sizes")
require("Not enough memory for video mode %dx%d" in video and
        "Video high-hunk allocation failed" in video,
        "video failure messages must identify the rejected allocation")
require("lvid->width, lvid->height, tbuffersize," in video,
        "video rejection must report the complete payload without double-counting cache")
require("requested_cache = D_SurfaceCacheForRes (vid.width, vid.height);" in video,
        "video diagnostics must report the resolution-aware cache request")
require("r_render_stack_min_available" in renderer and
        "R_RecordRendererMemoryBudgetFrame" in renderer and
        "R_WarpStackRequirement (&fallback_required)" in renderer,
        "renderer must track usage and report normal/fallback stack capacity")
require(
        "r_native_frame_warp_scratch[WARP_WIDTH * WARP_HEIGHT]" in native_frame and
        "r_native_frame_warp_output_row[640U]" in native_frame and
        "source_width > WARP_WIDTH || source_height > WARP_HEIGHT" in native_frame,
        "native Glide warp staging must match Quake's reduced source bounds")
require('default: return "no render yet";' in renderer and
        "r_warp_last_route = R_WARP_ROUTE_ALLOCATED;" in renderer,
        "warp allocation state must not claim a render route before rendering")
require("test-memory-budget.py" in runner,
        "memory budget regression must run in the host suite")

surface_cache = 2400 * 1024
z_buffer = 320 * 200 * 2
framebuffer = 320 * 201
alignment_pad = 16
video_payload = surface_cache + z_buffer + framebuffer + alignment_pad

require(surface_cache == 2_457_600, "320x200 surface-cache baseline")
require(z_buffer == 128_000, "320x200 Z-buffer baseline")
require(framebuffer == 64_320, "320x200 framebuffer baseline")
require(video_payload == 2_649_936 and video_payload + 16 == 2_649_952,
        "video payload and hunk header totals")
native_warp_scratch = 320 * 200 * 2
require(native_warp_scratch == 128_000,
        "native Glide warp scratch must fit the 320x200 RGB565 source")
native_warp_output_row = 640 * 2
native_warp_working_set = native_warp_scratch + native_warp_output_row
require(native_warp_output_row == 1_280 and native_warp_working_set == 129_280,
        "native Glide warp working set must retain a 320x200 source snapshot")
for value in ("2,457,600", "128,000", "1,280", "129,280", "64,320",
              "2,649,936", "2,649,952", "128,096", "128,176", "64,000"):
    require(value in doc, f"documentation must include source-derived value {value}")
require("| Native Glide warp scratch | 128,000 |" in doc,
        "documentation must distinguish native Glide warp scratch from software warp allocation")
require("| Native Glide warp output row | 1,280 |" in doc and
        "| Native Glide warp working set | 129,280 |" in doc,
        "documentation must include native Glide row expansion storage")

print("DOS engine and renderer memory budget checks: PASS")
