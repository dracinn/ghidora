#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host-side validator for Ghidora v1 interfaces:
  - Boot Manifest v1 (/ghidora/manifest.v1.json)
  - ASMP Shared Environment Registry v1 (/asmp/registry.v1.json)
  - Central Boot Log v1 (/ghidora/logs/boot.jsonl)

Zero third-party dependencies (Python 3 stdlib only).
"""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import re
import sys
from typing import Any

UUID_UPPER_RE = re.compile(
    r"^[0-9A-F]{8}-[0-9A-F]{4}-[0-9A-F]{4}-[0-9A-F]{4}-[0-9A-F]{12}$"
)
SHA256_LOWER_RE = re.compile(r"^[0-9a-f]{64}$")
SLUG_RE = re.compile(r"^[a-z0-9][a-z0-9-]*$")

VALID_KINDS = {"android", "android-recovery", "android-smoke", "linux", "windows"}
VALID_BACKENDS = {"ghidora-direct", "aura-windows"}
VALID_FAMILIES = {"android", "linux", "windows"}
VALID_STATES = {"installed", "staged", "reserved", "disabled"}
VALID_LOG_EVENTS = {
    "boot_start",
    "manifest_load",
    "verify",
    "menu_select",
    "handoff",
    "rollback",
    "error",
}
VALID_LOG_STATUSES = {"ok", "warn", "fail"}


class ValidationError(ValueError):
    """Raised when a Ghidora/ASMP v1 contract is violated."""


def _req(obj: dict[str, Any], key: str, expected_type: type | tuple[type, ...], ctx: str) -> Any:
    if key not in obj:
        raise ValidationError(f"{ctx}: missing required field '{key}'")
    val = obj[key]
    if isinstance(val, bool) and expected_type is int:
        raise ValidationError(f"{ctx}.{key}: expected int, got bool")
    if not isinstance(val, expected_type):
        raise ValidationError(f"{ctx}.{key}: wrong type {type(val).__name__}")
    return val


def _validate_artifact(art: Any, ctx: str, esp_root: Path | None = None) -> None:
    if not isinstance(art, dict):
        raise ValidationError(f"{ctx}: artifact must be an object")
    path_str = _req(art, "path", str, ctx)
    size = _req(art, "size_bytes", int, ctx)
    digest = _req(art, "sha256", str, ctx)
    if not path_str or path_str.startswith("/") or ".." in Path(path_str).parts:
        raise ValidationError(f"{ctx}.path: must be a safe relative ESP path: {path_str!r}")
    if size < 1:
        raise ValidationError(f"{ctx}.size_bytes: must be >= 1")
    if not SHA256_LOWER_RE.match(digest):
        raise ValidationError(f"{ctx}.sha256: must be 64 lowercase hex chars")
    if esp_root is not None:
        fpath = esp_root / path_str
        if not fpath.is_file():
            raise ValidationError(f"{ctx}: artifact missing on ESP: {fpath}")
        actual_size = fpath.stat().st_size
        if actual_size != size:
            raise ValidationError(
                f"{ctx}: size mismatch for {path_str} (manifest={size}, disk={actual_size})"
            )
        actual_sha = hashlib.sha256(fpath.read_bytes()).hexdigest()
        if actual_sha != digest:
            raise ValidationError(
                f"{ctx}: sha256 mismatch for {path_str} (manifest={digest}, disk={actual_sha})"
            )


def validate_manifest(data: Any, esp_root: Path | None = None) -> None:
    if not isinstance(data, dict):
        raise ValidationError("manifest: root must be a JSON object")
    if _req(data, "schema_version", int, "manifest") != 1:
        raise ValidationError("manifest.schema_version: must be 1")
    gen = _req(data, "generation", int, "manifest")
    if gen < 1:
        raise ValidationError("manifest.generation: must be >= 1")
    prev = data.get("previous_generation")
    if prev is not None:
        if isinstance(prev, bool) or not isinstance(prev, int) or prev < 1 or prev >= gen:
            raise ValidationError("manifest.previous_generation: must be null or int in [1, generation)")
    esp_uuid = _req(data, "esp_partuuid", str, "manifest")
    if not UUID_UPPER_RE.match(esp_uuid):
        raise ValidationError(f"manifest.esp_partuuid: must be uppercase UUID, got {esp_uuid!r}")
    default_entry = _req(data, "default_entry", str, "manifest")
    entries = _req(data, "entries", list, "manifest")
    if not entries:
        raise ValidationError("manifest.entries: must contain at least one entry")

    seen_ids: set[str] = set()
    for i, entry in enumerate(entries):
        ctx = f"manifest.entries[{i}]"
        if not isinstance(entry, dict):
            raise ValidationError(f"{ctx}: must be an object")
        eid = _req(entry, "id", str, ctx)
        if not SLUG_RE.match(eid):
            raise ValidationError(f"{ctx}.id: invalid slug {eid!r}")
        if eid in seen_ids:
            raise ValidationError(f"{ctx}.id: duplicate entry id {eid!r}")
        seen_ids.add(eid)
        label = _req(entry, "label", str, ctx)
        if not label:
            raise ValidationError(f"{ctx}.label: must be non-empty")
        kind = _req(entry, "kind", str, ctx)
        if kind not in VALID_KINDS:
            raise ValidationError(f"{ctx}.kind: invalid kind {kind!r}")
        backend = _req(entry, "backend", str, ctx)
        if backend not in VALID_BACKENDS:
            raise ValidationError(f"{ctx}.backend: invalid backend {backend!r}")
        arts = _req(entry, "artifacts", dict, ctx)
        for req_art in ("kernel", "dtb"):
            if req_art not in arts:
                raise ValidationError(f"{ctx}.artifacts: missing '{req_art}'")
            _validate_artifact(arts[req_art], f"{ctx}.artifacts.{req_art}", esp_root)
        if "initramfs" in arts:
            _validate_artifact(arts["initramfs"], f"{ctx}.artifacts.initramfs", esp_root)
        extra_arts = set(arts) - {"kernel", "dtb", "initramfs"}
        if extra_arts:
            raise ValidationError(f"{ctx}.artifacts: unknown keys {sorted(extra_arts)}")

    if default_entry not in seen_ids:
        raise ValidationError(f"manifest.default_entry: {default_entry!r} not found in entries")


def validate_registry(data: Any) -> None:
    if not isinstance(data, dict):
        raise ValidationError("registry: root must be a JSON object")
    if _req(data, "schema_version", int, "registry") != 1:
        raise ValidationError("registry.schema_version: must be 1")
    _req(data, "updated_at", str, "registry")
    dev = _req(data, "device", dict, "registry")
    for k in ("model", "board", "soc"):
        if not _req(dev, k, str, "registry.device"):
            raise ValidationError(f"registry.device.{k}: must be non-empty")
    esp = _req(data, "esp", dict, "registry")
    if not UUID_UPPER_RE.match(_req(esp, "partuuid", str, "registry.esp")):
        raise ValidationError("registry.esp.partuuid: must be uppercase UUID")
    if _req(esp, "size_bytes", int, "registry.esp") < 1:
        raise ValidationError("registry.esp.size_bytes: must be >= 1")
    if _req(data, "reserved_free_bytes", int, "registry") < 0:
        raise ValidationError("registry.reserved_free_bytes: must be >= 0")

    envs = _req(data, "environments", list, "registry")
    seen_ids: set[str] = set()
    for i, env in enumerate(envs):
        ctx = f"registry.environments[{i}]"
        if not isinstance(env, dict):
            raise ValidationError(f"{ctx}: must be an object")
        eid = _req(env, "id", str, ctx)
        if not SLUG_RE.match(eid) or eid in seen_ids:
            raise ValidationError(f"{ctx}.id: invalid or duplicate id {eid!r}")
        seen_ids.add(eid)
        if _req(env, "os_family", str, ctx) not in VALID_FAMILIES:
            raise ValidationError(f"{ctx}.os_family: invalid value")
        if not _req(env, "label", str, ctx):
            raise ValidationError(f"{ctx}.label: must be non-empty")
        if _req(env, "state", str, ctx) not in VALID_STATES:
            raise ValidationError(f"{ctx}.state: invalid value")
        parts = _req(env, "partitions", list, ctx)
        for j, part in enumerate(parts):
            pctx = f"{ctx}.partitions[{j}]"
            if not isinstance(part, dict):
                raise ValidationError(f"{pctx}: must be an object")
            _req(part, "role", str, pctx)
            _req(part, "fs", str, pctx)
            if _req(part, "size_bytes", int, pctx) < 1:
                raise ValidationError(f"{pctx}.size_bytes: must be >= 1")
            pu = _req(part, "partuuid", str, pctx)
            if not UUID_UPPER_RE.match(pu):
                raise ValidationError(
                    f"{pctx}.partuuid: must be uppercase GPT PARTUUID (never BSD diskXsY), got {pu!r}"
                )


def validate_boot_log(lines: list[str]) -> int:
    """Validate JSONL central boot log records. Enforces monotonic seq and D4 exclusion."""
    last_seq = 0
    count = 0
    for idx, raw in enumerate(lines, start=1):
        line = raw.strip()
        if not line:
            continue
        try:
            rec = json.loads(line)
        except json.JSONDecodeError as exc:
            raise ValidationError(f"boot.jsonl:{idx}: invalid JSON: {exc}") from exc
        ctx = f"boot.jsonl:{idx}"
        if not isinstance(rec, dict):
            raise ValidationError(f"{ctx}: record must be an object")
        if _req(rec, "v", int, ctx) != 1:
            raise ValidationError(f"{ctx}.v: must be 1")
        seq = _req(rec, "seq", int, ctx)
        if seq <= last_seq:
            raise ValidationError(f"{ctx}.seq: must increase monotonically ({seq} <= {last_seq})")
        last_seq = seq
        if _req(rec, "gen", int, ctx) < 1:
            raise ValidationError(f"{ctx}.gen: must be >= 1")
        if _req(rec, "event", str, ctx) not in VALID_LOG_EVENTS:
            raise ValidationError(f"{ctx}.event: invalid event")
        if _req(rec, "status", str, ctx) not in VALID_LOG_STATUSES:
            raise ValidationError(f"{ctx}.status: invalid status")
        # D4 boundary: RecoveryOS logs must never be ingested into Ghidora's central log
        detail = rec.get("detail", "")
        entry = rec.get("entry", "")
        if isinstance(detail, str) and len(detail) > 256:
            raise ValidationError(f"{ctx}.detail: exceeds 256 char limit")
        for field_val in (str(detail), str(entry)):
            if "recoveryos" in field_val.lower():
                raise ValidationError(f"{ctx}: RecoveryOS interaction forbidden by D4")
        count += 1
    return count


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Validate Ghidora v1 interface files")
    ap.add_argument("kind", choices=["manifest", "registry", "log"])
    ap.add_argument("file", type=Path)
    ap.add_argument("--esp-root", type=Path, default=None, help="Verify manifest artifacts on disk")
    args = ap.parse_args(argv)

    try:
        if args.kind == "manifest":
            validate_manifest(json.loads(args.file.read_text()), esp_root=args.esp_root)
        elif args.kind == "registry":
            validate_registry(json.loads(args.file.read_text()))
        else:
            validate_boot_log(args.file.read_text().splitlines())
    except (OSError, json.JSONDecodeError, ValidationError) as exc:
        print(f"INVALID: {exc}", file=sys.stderr)
        return 1
    print(f"OK: {args.kind} ({args.file})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
