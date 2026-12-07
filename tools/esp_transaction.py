#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Transactional ESP updater, rollback manager, and 4K-safe roundtrip writer for Ghidora (D1).

Never performs ad-hoc file-by-file overwrites:
  1. Validate manifest + source artifact SHA-256 digests before touching ESP.
  2. Stage generation N into /ghidora/gen/<N>/ with full readback digest proof.
  3. Atomically flip /ghidora/manifest.v1.json.
  4. Support verified rollback to previous_generation.
  5. Append structured JSONL events to /ghidora/logs/boot.jsonl (512 KiB rotation).
  6. Provide 4K-aligned whole-image writeback with post-write SHA-256 proof.
"""

from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path
import shutil
from typing import Any

from tools.ghidora_validate import ValidationError, validate_boot_log, validate_manifest

LOG_MAX_BYTES = 512 * 1024
ACTIVE_MANIFEST_REL = Path("ghidora/manifest.v1.json")
LOG_REL = Path("ghidora/logs/boot.jsonl")
PREV_LOG_REL = Path("ghidora/logs/boot.prev.jsonl")


class TransactionError(RuntimeError):
    """Raised when a transactional ESP update or rollback fails verification."""


def _sha256_file(path: Path, chunk_size: int = 1024 * 1024) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while True:
            buf = f.read(chunk_size)
            if not buf:
                break
            h.update(buf)
    return h.hexdigest()


def _atomic_write_json(dest: Path, data: dict[str, Any]) -> None:
    dest.parent.mkdir(parents=True, exist_ok=True)
    tmp = dest.with_suffix(dest.suffix + ".tmp")
    tmp.write_text(json.dumps(data, indent=2, sort_keys=True) + "\n")
    os.replace(tmp, dest)


def _append_boot_log(
    esp_root: Path,
    *,
    gen: int,
    event: str,
    status: str,
    entry: str | None = None,
    detail: str | None = None,
) -> None:
    log_path = esp_root / LOG_REL
    prev_path = esp_root / PREV_LOG_REL
    log_path.parent.mkdir(parents=True, exist_ok=True)

    next_seq = 1
    if log_path.is_file():
        lines = [ln for ln in log_path.read_text().splitlines() if ln.strip()]
        if lines:
            last = json.loads(lines[-1])
            next_seq = int(last["seq"]) + 1
        if log_path.stat().st_size >= LOG_MAX_BYTES:
            os.replace(log_path, prev_path)

    rec: dict[str, Any] = {
        "v": 1,
        "seq": next_seq,
        "gen": gen,
        "event": event,
        "status": status,
    }
    if entry is not None:
        rec["entry"] = entry
    if detail is not None:
        rec["detail"] = detail[:256]

    line = json.dumps(rec, separators=(",", ":"))
    validate_boot_log([line])
    with log_path.open("a", encoding="utf-8") as f:
        f.write(line + "\n")


def stage_generation(esp_root: Path, manifest: dict[str, Any], source_root: Path) -> Path:
    """Transactionally stage and activate a new boot manifest generation on esp_root."""
    # 1. Validate manifest schema + source artifacts before mutating esp_root
    try:
        validate_manifest(manifest, esp_root=source_root)
    except ValidationError as exc:
        raise TransactionError(f"pre-flight manifest validation failed: {exc}") from exc

    gen = int(manifest["generation"])
    active_path = esp_root / ACTIVE_MANIFEST_REL

    # 2. Enforce monotonic generation progression
    if active_path.is_file():
        current = json.loads(active_path.read_text())
        cur_gen = int(current["generation"])
        if gen != cur_gen + 1:
            raise TransactionError(
                f"non-monotonic generation: active={cur_gen}, requested={gen} (expected {cur_gen + 1})"
            )
        if manifest.get("previous_generation") != cur_gen:
            raise TransactionError(
                f"previous_generation must equal current active generation {cur_gen}"
            )
    else:
        if gen != 1:
            raise TransactionError(f"initial generation must be 1, got {gen}")

    # 3. Copy artifacts into isolated generation directory and verify every file on disk
    gen_dir = esp_root / "ghidora" / "gen" / str(gen)
    if gen_dir.exists():
        raise TransactionError(f"generation directory already exists: {gen_dir}")

    try:
        copied: set[str] = set()
        for entry in manifest["entries"]:
            for art in entry["artifacts"].values():
                rel = art["path"]
                if rel in copied:
                    continue
                src = source_root / rel
                dst = gen_dir / rel
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(src, dst)
                copied.add(rel)

        # Verify staged generation directory byte-for-byte
        validate_manifest(manifest, esp_root=gen_dir)
        _atomic_write_json(gen_dir / "manifest.v1.json", manifest)

        # 4. Atomic activation flip
        _atomic_write_json(active_path, manifest)
        _append_boot_log(
            esp_root,
            gen=gen,
            event="manifest_load",
            status="ok",
            entry=manifest["default_entry"],
            detail=f"activated generation {gen}",
        )
    except Exception as exc:
        if gen_dir.exists():
            shutil.rmtree(gen_dir, ignore_errors=True)
        raise TransactionError(f"staging generation {gen} aborted: {exc}") from exc

    return active_path


def rollback_generation(esp_root: Path) -> int:
    """Roll back active manifest to previous_generation after re-verifying all its artifacts."""
    active_path = esp_root / ACTIVE_MANIFEST_REL
    if not active_path.is_file():
        raise TransactionError("no active manifest to roll back")

    current = json.loads(active_path.read_text())
    prev_gen = current.get("previous_generation")
    if prev_gen is None:
        raise TransactionError("active manifest has no previous_generation for rollback")

    prev_dir = esp_root / "ghidora" / "gen" / str(prev_gen)
    prev_manifest_path = prev_dir / "manifest.v1.json"
    if not prev_manifest_path.is_file():
        raise TransactionError(f"previous generation manifest missing: {prev_manifest_path}")

    prev_manifest = json.loads(prev_manifest_path.read_text())
    try:
        validate_manifest(prev_manifest, esp_root=prev_dir)
    except ValidationError as exc:
        raise TransactionError(f"previous generation {prev_gen} failed integrity check: {exc}") from exc

    _atomic_write_json(active_path, prev_manifest)
    _append_boot_log(
        esp_root,
        gen=prev_gen,
        event="rollback",
        status="ok",
        entry=prev_manifest["default_entry"],
        detail=f"rolled back from generation {current['generation']} to {prev_gen}",
    )
    return int(prev_gen)


def dd_roundtrip_verify(image_path: Path, target_path: Path, block_size: int = 1024 * 1024) -> str:
    """4K-aligned whole-image writeback with pre-write and readback SHA-256 verification."""
    if block_size % 4096 != 0:
        raise TransactionError("block_size must be 4096-byte aligned for Apple Silicon NVMe")
    expected_size = image_path.stat().st_size
    if expected_size == 0 or expected_size % 4096 != 0:
        raise TransactionError(f"image size {expected_size} must be non-zero and 4096-byte aligned")

    expected_sha = _sha256_file(image_path, chunk_size=block_size)

    with image_path.open("rb") as src, target_path.open("r+b" if target_path.exists() else "wb") as dst:
        while True:
            buf = src.read(block_size)
            if not buf:
                break
            dst.write(buf)
        dst.flush()
        os.fsync(dst.fileno())

    # Whole-target readback proof (bounded to expected_size for raw block devices)
    h = hashlib.sha256()
    remaining = expected_size
    with target_path.open("rb") as verify:
        while remaining > 0:
            chunk = verify.read(min(block_size, remaining))
            if not chunk:
                raise TransactionError("short read during post-write verification")
            h.update(chunk)
            remaining -= len(chunk)
    actual_sha = h.hexdigest()
    if actual_sha != expected_sha:
        raise TransactionError(
            f"post-write digest mismatch: expected={expected_sha}, actual={actual_sha}"
        )
    return actual_sha
