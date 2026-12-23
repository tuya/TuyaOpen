#!/usr/bin/env python3
# coding=utf-8
"""
Thin, platform-agnostic reader, validator, stale-guard, and terminal summary
formatter for `<output_root>/artifacts/build-manifest.json` (Schema v1).

The SDK main repository intentionally contains ZERO chip- or platform-specific
artifact parsers. Each platform produces `artifacts/build-manifest.json` per
`docs/build-manifest-spec.md`; unadapted platforms simply omit the file and are
skipped silently without failing the build.
"""

from __future__ import annotations

from datetime import datetime
import json
import os
import posixpath
import shutil
from typing import Any, Dict, List, Optional, Tuple


ARTIFACTS_DIR_NAME = "artifacts"
MANIFEST_FILENAME = "build-manifest.json"
SUPPORTED_SCHEMA_VERSION = 1

VALID_TARGET_TYPES = frozenset({"mcu", "linux"})
VALID_PRODUCT_LINES = frozenset({"tuyaos", "tuyaopen"})
VALID_ARTIFACT_ROLES = frozenset({"QIO", "UA", "UG", "ELF", "BINPKG", "OTHER"})
VALID_PARTITION_TYPES = frozenset({
    "boot", "app", "ota", "data", "fs", "nvs", "rf", "reserved", "other",
})
VALID_MEMORY_KINDS = frozenset({"sram", "dram", "iram", "tcm", "psram", "other"})


def manifest_path_for(output_root: str) -> str:
    """Return `<output_root>/artifacts/build-manifest.json`."""
    return os.path.join(output_root, ARTIFACTS_DIR_NAME, MANIFEST_FILENAME)


def _is_non_empty_str(value: Any) -> bool:
    return isinstance(value, str) and len(value.strip()) > 0


def _is_non_neg_int(value: Any) -> bool:
    return isinstance(value, int) and not isinstance(value, bool) and value >= 0


def _is_iso8601_timestamp(value: Any) -> bool:
    if not _is_non_empty_str(value):
        return False
    raw = value.strip()
    if "T" not in raw and "t" not in raw and " " not in raw:
        return False
    normalized = raw[:-1] + "+00:00" if raw.endswith(("Z", "z")) else raw
    try:
        datetime.fromisoformat(normalized)
    except ValueError:
        return False
    return True


def _is_valid_rel_posix_path(rel_path: Any) -> bool:
    if not _is_non_empty_str(rel_path):
        return False
    if "\\" in rel_path:
        return False
    if rel_path.startswith("/") or posixpath.isabs(rel_path):
        return False
    # Reject Windows drive prefixes like "C:/..."
    if len(rel_path) >= 2 and rel_path[1] == ":":
        return False
    parts = rel_path.split("/")
    if any(p in ("", ".", "..") for p in parts):
        return False
    return True


def _resolve_under_root(output_root: str, rel_path: str) -> str:
    return os.path.join(output_root, *rel_path.split("/"))


def _check_rel_file(
    errors: List[str],
    field_name: str,
    rel_path: Any,
    output_root: str,
    *,
    require_exists: bool = True,
) -> None:
    if not _is_valid_rel_posix_path(rel_path):
        errors.append(
            f"{field_name}: must be a clean relative POSIX path without '..' (got {rel_path!r})"
        )
        return
    if require_exists:
        abs_path = _resolve_under_root(output_root, rel_path)
        real_root = os.path.realpath(output_root)
        real_target = os.path.realpath(abs_path)
        try:
            within_root = os.path.commonpath([real_root, real_target]) == real_root
        except ValueError:
            within_root = False
        if not within_root or real_target == real_root:
            errors.append(
                f"{field_name}: resolved path escapes output_root ({rel_path})"
            )
            return
        if not os.path.isfile(real_target):
            errors.append(f"{field_name}: referenced file does not exist ({rel_path})")


def validate_manifest(
    data: Any,
    output_root: str,
    *,
    expected_name: Optional[str] = None,
    expected_version: Optional[str] = None,
    check_files: bool = True,
) -> Tuple[bool, List[str]]:
    """Validate a parsed build-manifest dict against Schema v1.

    Returns `(is_valid, errors)`. Unknown fields are ignored for forward
    compatibility.
    """
    errors: List[str] = []
    if not isinstance(data, dict):
        return False, ["manifest root must be a JSON object"]

    # 1. schemaVersion & generatedAt
    schema_version = data.get("schemaVersion")
    if type(schema_version) is not int or schema_version != SUPPORTED_SCHEMA_VERSION:
        errors.append(
            f"schemaVersion: expected {SUPPORTED_SCHEMA_VERSION}, got {schema_version!r}"
        )
    if not _is_iso8601_timestamp(data.get("generatedAt")):
        errors.append("generatedAt: required non-empty ISO-8601 string")

    # 2. project (required)
    project = data.get("project")
    if not isinstance(project, dict):
        errors.append("project: required object")
    else:
        for req in ("name", "version", "platform", "chip"):
            if not _is_non_empty_str(project.get(req)):
                errors.append(f"project.{req}: required non-empty string")
        target_type = project.get("targetType")
        if target_type not in VALID_TARGET_TYPES:
            errors.append(
                f"project.targetType: must be one of {sorted(VALID_TARGET_TYPES)}, got {target_type!r}"
            )
        product_line = project.get("productLine")
        if product_line is not None and product_line not in VALID_PRODUCT_LINES:
            errors.append(
                f"project.productLine: must be one of {sorted(VALID_PRODUCT_LINES)}, got {product_line!r}"
            )
        if expected_name and project.get("name") != expected_name:
            errors.append(
                f"project.name: stale manifest (expected {expected_name!r}, got {project.get('name')!r})"
            )
        if expected_version and project.get("version") != expected_version:
            errors.append(
                f"project.version: stale manifest (expected {expected_version!r}, got {project.get('version')!r})"
            )

    # 3. artifacts (required, at least 1 item)
    artifacts = data.get("artifacts")
    if not isinstance(artifacts, list) or len(artifacts) == 0:
        errors.append("artifacts: required non-empty list")
    else:
        for idx, item in enumerate(artifacts):
            prefix = f"artifacts[{idx}]"
            if not isinstance(item, dict):
                errors.append(f"{prefix}: must be an object")
                continue
            if item.get("role") not in VALID_ARTIFACT_ROLES:
                errors.append(
                    f"{prefix}.role: must be one of {sorted(VALID_ARTIFACT_ROLES)}, got {item.get('role')!r}"
                )
            _check_rel_file(
                errors, f"{prefix}.path", item.get("path"), output_root, require_exists=check_files
            )
            if not _is_non_neg_int(item.get("sizeBytes")):
                errors.append(f"{prefix}.sizeBytes: required non-negative integer")
            if item.get("capacityBytes") is not None and not _is_non_neg_int(item.get("capacityBytes")):
                errors.append(f"{prefix}.capacityBytes: must be a non-negative integer")

    # 4. symbols (optional)
    symbols = data.get("symbols")
    if symbols is not None:
        if not isinstance(symbols, list):
            errors.append("symbols: must be a list")
        else:
            for idx, sym in enumerate(symbols):
                prefix = f"symbols[{idx}]"
                if not isinstance(sym, dict):
                    errors.append(f"{prefix}: must be an object")
                    continue
                if not _is_non_empty_str(sym.get("core")):
                    errors.append(f"{prefix}.core: required non-empty string")
                has_elf = sym.get("elf") is not None
                has_map = sym.get("map") is not None
                if not has_elf and not has_map:
                    errors.append(f"{prefix}: must specify at least one of 'elf' or 'map'")
                if has_elf:
                    _check_rel_file(
                        errors, f"{prefix}.elf", sym.get("elf"), output_root, require_exists=check_files
                    )
                if has_map:
                    _check_rel_file(
                        errors, f"{prefix}.map", sym.get("map"), output_root, require_exists=check_files
                    )

    # 5. flashPlan (optional)
    flash_plan = data.get("flashPlan")
    if flash_plan is not None:
        if not isinstance(flash_plan, dict):
            errors.append("flashPlan: must be an object")
        else:
            if not _is_non_empty_str(flash_plan.get("device")):
                errors.append("flashPlan.device: required non-empty string")
            default_mode = flash_plan.get("defaultMode")
            modes = flash_plan.get("modes")
            if not isinstance(modes, dict) or len(modes) == 0:
                errors.append("flashPlan.modes: required non-empty object")
            else:
                if not _is_non_empty_str(default_mode) or default_mode not in modes:
                    errors.append(
                        f"flashPlan.defaultMode: must name an existing mode in flashPlan.modes (got {default_mode!r})"
                    )
                for mode_name, segs in modes.items():
                    if not isinstance(segs, list) or len(segs) == 0:
                        errors.append(f"flashPlan.modes.{mode_name}: must be a non-empty list")
                        continue
                    for idx, seg in enumerate(segs):
                        prefix = f"flashPlan.modes.{mode_name}[{idx}]"
                        if not isinstance(seg, dict):
                            errors.append(f"{prefix}: must be an object")
                            continue
                        _check_rel_file(
                            errors, f"{prefix}.path", seg.get("path"), output_root, require_exists=check_files
                        )
                        if not _is_non_neg_int(seg.get("offset")):
                            errors.append(f"{prefix}.offset: required non-negative integer")
                        if not _is_non_neg_int(seg.get("sizeBytes")):
                            errors.append(f"{prefix}.sizeBytes: required non-negative integer")

    # 6. flash (optional)
    flash = data.get("flash")
    if flash is not None:
        if not isinstance(flash, dict):
            errors.append("flash: must be an object")
        else:
            total_bytes = flash.get("totalBytes")
            if not _is_non_neg_int(total_bytes) or total_bytes == 0:
                errors.append("flash.totalBytes: required positive integer")
            partitions = flash.get("partitions")
            if not isinstance(partitions, list):
                errors.append("flash.partitions: required list")
            else:
                prev_end = -1
                prev_offset = -1
                for idx, part in enumerate(partitions):
                    prefix = f"flash.partitions[{idx}]"
                    if not isinstance(part, dict):
                        errors.append(f"{prefix}: must be an object")
                        continue
                    if not _is_non_empty_str(part.get("name")):
                        errors.append(f"{prefix}.name: required non-empty string")
                    offset = part.get("offset")
                    size_bytes = part.get("sizeBytes")
                    if not _is_non_neg_int(offset):
                        errors.append(f"{prefix}.offset: required non-negative integer")
                    if not _is_non_neg_int(size_bytes) or size_bytes == 0:
                        errors.append(f"{prefix}.sizeBytes: required positive integer")
                    if part.get("type") not in VALID_PARTITION_TYPES:
                        errors.append(
                            f"{prefix}.type: must be one of {sorted(VALID_PARTITION_TYPES)}, got {part.get('type')!r}"
                        )
                    usable = part.get("usableBytes")
                    if usable is not None and (not _is_non_neg_int(usable) or usable == 0):
                        errors.append(f"{prefix}.usableBytes: must be a positive integer")
                    used = part.get("usedBytes")
                    if used is not None and not _is_non_neg_int(used):
                        errors.append(f"{prefix}.usedBytes: must be a non-negative integer or null")
                    if _is_non_neg_int(offset) and _is_non_neg_int(size_bytes):
                        if offset < prev_offset:
                            errors.append(f"{prefix}.offset: partitions must be sorted by ascending offset")
                        elif prev_end >= 0 and offset < prev_end:
                            errors.append(
                                f"{prefix}.offset: overlaps previous partition (offset={offset} < prev_end={prev_end})"
                            )
                        end = offset + size_bytes
                        if _is_non_neg_int(total_bytes) and total_bytes > 0 and end > total_bytes:
                            errors.append(
                                f"{prefix}: exceeds flash.totalBytes ({end} > {total_bytes})"
                            )
                        prev_offset = offset
                        prev_end = max(prev_end, end)

    # 7. memory (optional)
    memory = data.get("memory")
    if memory is not None:
        if not isinstance(memory, dict):
            errors.append("memory: must be an object")
        else:
            regions = memory.get("regions")
            if not isinstance(regions, list):
                errors.append("memory.regions: required list")
            else:
                for idx, reg in enumerate(regions):
                    prefix = f"memory.regions[{idx}]"
                    if not isinstance(reg, dict):
                        errors.append(f"{prefix}: must be an object")
                        continue
                    if not _is_non_empty_str(reg.get("name")):
                        errors.append(f"{prefix}.name: required non-empty string")
                    if reg.get("kind") not in VALID_MEMORY_KINDS:
                        errors.append(
                            f"{prefix}.kind: must be one of {sorted(VALID_MEMORY_KINDS)}, got {reg.get('kind')!r}"
                        )
                    if not _is_non_neg_int(reg.get("usedBytes")):
                        errors.append(f"{prefix}.usedBytes: required non-negative integer")
                    reg_total = reg.get("totalBytes")
                    if reg_total is not None and not _is_non_neg_int(reg_total):
                        errors.append(f"{prefix}.totalBytes: must be a non-negative integer or null")
                    origin = reg.get("origin")
                    if origin is not None and not _is_non_neg_int(origin):
                        errors.append(f"{prefix}.origin: must be a non-negative integer")
            summary = memory.get("summary")
            if summary is not None:
                if not isinstance(summary, dict):
                    errors.append("memory.summary: must be an object")
                else:
                    for key in ("sram", "psram"):
                        entry = summary.get(key)
                        if entry is None:
                            continue
                        if not isinstance(entry, dict):
                            errors.append(f"memory.summary.{key}: must be an object")
                            continue
                        if not _is_non_neg_int(entry.get("usedBytes")):
                            errors.append(f"memory.summary.{key}.usedBytes: required non-negative integer")
                        if not _is_non_neg_int(entry.get("totalBytes")):
                            errors.append(f"memory.summary.{key}.totalBytes: required non-negative integer")

    # 8. modules (optional)
    modules = data.get("modules")
    if modules is not None:
        if not isinstance(modules, dict):
            errors.append("modules: must be an object")
        else:
            items = modules.get("items")
            if not isinstance(items, list):
                errors.append("modules.items: required list")
            else:
                for idx, mod in enumerate(items):
                    prefix = f"modules.items[{idx}]"
                    if not isinstance(mod, dict):
                        errors.append(f"{prefix}: must be an object")
                        continue
                    if not _is_non_empty_str(mod.get("name")):
                        errors.append(f"{prefix}.name: required non-empty string")
                    if not _is_non_neg_int(mod.get("flashBytes")):
                        errors.append(f"{prefix}.flashBytes: required non-negative integer")
                    if not _is_non_neg_int(mod.get("ramBytes")):
                        errors.append(f"{prefix}.ramBytes: required non-negative integer")

    return len(errors) == 0, errors


def load_build_manifest(
    output_root: str,
    *,
    expected_name: Optional[str] = None,
    expected_version: Optional[str] = None,
    check_files: bool = True,
) -> Tuple[Optional[Dict[str, Any]], List[str]]:
    """Load and validate `<output_root>/artifacts/build-manifest.json`.

    - File missing -> `(None, [])` (silent no-op for unadapted platforms).
    - Invalid JSON or schema errors -> `(None, errors)`.
    - Valid -> `(manifest_dict, [])`.
    """
    mpath = manifest_path_for(output_root)
    if not os.path.isfile(mpath):
        return None, []
    try:
        with open(mpath, "r", encoding="utf-8") as f:
            data = json.load(f)
    except (OSError, json.JSONDecodeError) as exc:
        return None, [f"failed to parse {ARTIFACTS_DIR_NAME}/{MANIFEST_FILENAME}: {exc}"]

    ok, errors = validate_manifest(
        data,
        output_root,
        expected_name=expected_name,
        expected_version=expected_version,
        check_files=check_files,
    )
    if not ok:
        return None, errors
    return data, []


def prune_stale_artifacts_dir(
    bin_dir: str,
    expected_name: str,
    expected_version: str,
) -> bool:
    """Remove `<bin_dir>/artifacts/` if it contains a manifest for another app/version.

    Protects against switching apps/versions or switching to an unadapted
    platform where an old `artifacts/` directory in `.build/bin` would otherwise
    be copied into the new `dist/<app>_<ver>/`.
    Returns True if a stale `artifacts/` directory was removed.
    """
    artifacts_dir = os.path.join(bin_dir, ARTIFACTS_DIR_NAME)
    mpath = os.path.join(artifacts_dir, MANIFEST_FILENAME)
    if not os.path.isfile(mpath):
        return False
    try:
        with open(mpath, "r", encoding="utf-8") as f:
            data = json.load(f)
    except (OSError, json.JSONDecodeError):
        return False
    project = data.get("project") if isinstance(data, dict) else None
    if not isinstance(project, dict):
        return False
    if project.get("name") == expected_name and project.get("version") == expected_version:
        return False
    shutil.rmtree(artifacts_dir, ignore_errors=True)
    return True


def _fmt_bytes(num_bytes: int) -> str:
    if num_bytes >= 1024 * 1024:
        return f"{num_bytes / (1024 * 1024):.2f} MB"
    if num_bytes >= 1024:
        return f"{num_bytes / 1024:.1f} KB"
    return f"{num_bytes} B"


def _pct_tag(used: int, cap: int, *, warn_threshold: Optional[float] = 85.0) -> str:
    if cap <= 0:
        return ""
    pct = (used / cap) * 100.0
    warn = "  [!]" if (warn_threshold is not None and pct >= warn_threshold) else ""
    return f"({pct:5.1f}%){warn}"


def format_manifest_summary(
    manifest: Dict[str, Any],
    output_root: Optional[str] = None,
) -> str:
    """Format a compact, human-readable terminal summary for `tos.py build`."""
    lines: List[str] = []

    flash = manifest.get("flash")
    if isinstance(flash, dict) and _is_non_neg_int(flash.get("totalBytes")):
        src = flash.get("source")
        src_note = f"  [{src}]" if _is_non_empty_str(src) else ""
        lines.append(f" Flash ({_fmt_bytes(flash['totalBytes'])}){src_note}")
        parts = flash.get("partitions") or []
        other_bytes = 0
        for part in parts:
            if not isinstance(part, dict):
                continue
            used = part.get("usedBytes")
            size_b = part.get("sizeBytes", 0)
            usable = part.get("usableBytes") or size_b
            ptype = part.get("type", "")
            name = part.get("name", "")
            if used is not None:
                lines.append(
                    f"   {name:<20} {_fmt_bytes(used):>9} / {_fmt_bytes(usable):<9} {_pct_tag(used, usable)}"
                )
            elif ptype in ("app", "ota"):
                lines.append(
                    f"   {name:<20} {'-':>9} / {_fmt_bytes(size_b):<9} ({ptype})"
                )
            else:
                other_bytes += size_b
        if other_bytes > 0:
            lines.append(f"   {'other partitions':<20} {'-':>9} / {_fmt_bytes(other_bytes):<9}")

    memory = manifest.get("memory")
    if isinstance(memory, dict):
        summary = memory.get("summary") or {}
        src = memory.get("source")
        src_note = f"  [{src}]" if _is_non_empty_str(src) else ""
        sram = summary.get("sram") if isinstance(summary, dict) else None
        psram = summary.get("psram") if isinstance(summary, dict) else None
        if isinstance(sram, dict) and sram.get("totalBytes", 0) > 0:
            lines.append(
                f" SRAM  ({_fmt_bytes(sram['totalBytes'])}){src_note}  "
                f"{_fmt_bytes(sram['usedBytes'])} / {_fmt_bytes(sram['totalBytes'])} "
                f"{_pct_tag(sram['usedBytes'], sram['totalBytes'])}"
            )
        else:
            lines.append(f" Memory{src_note}")
        for reg in memory.get("regions") or []:
            if not isinstance(reg, dict):
                continue
            kind = reg.get("kind", "")
            if kind not in ("sram", "dram", "iram", "psram"):
                continue
            # Keep terminal summary concise: skip 0-byte psram slab noise when summary exists
            if kind == "psram" and isinstance(psram, dict) and reg.get("usedBytes", 0) == 0:
                continue
            rname = reg.get("name", "")
            rused = reg.get("usedBytes", 0)
            rtotal = reg.get("totalBytes")
            if rtotal:
                threshold = None if rname.upper() == "SWAP" else 85.0
                lines.append(
                    f"   {rname:<20} {_fmt_bytes(rused):>9} / {_fmt_bytes(rtotal):<9} {_pct_tag(rused, rtotal, warn_threshold=threshold)}"
                )
            else:
                lines.append(f"   {rname:<20} {_fmt_bytes(rused):>9}")
        if isinstance(psram, dict) and psram.get("totalBytes", 0) > 0:
            lines.append(
                f" PSRAM ({_fmt_bytes(psram['totalBytes'])})  "
                f"{_fmt_bytes(psram['usedBytes'])} / {_fmt_bytes(psram['totalBytes'])} "
                f"{_pct_tag(psram['usedBytes'], psram['totalBytes'])}"
            )

    if not lines:
        return ""

    if output_root:
        lines.append(f" Manifest : {manifest_path_for(output_root)}")

    header = "====================[ BUILD MANIFEST ]=================="
    footer = "========================================================"
    return "\n" + header + "\n" + "\n".join(lines) + "\n" + footer + "\n"
