#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Ghidora direct-boot stage2 composer and ESP manifest v1 bundler.

Composes `ghidora.bin` + FDT (`j313.dtb`) + boot variables into a direct-boot
`boot.bin` WITHOUT embedding u-boot (per docs/DESIGN.md: u-boot is dead weight
in the direct kernel boot path).

Also bundles a verifiable ESP staging directory and emits a complete
`manifest.v1.json` validated by `tools.ghidora_validate`.
"""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
from typing import Any

from tools.esp_transaction import stage_generation
from tools.ghidora_validate import validate_manifest

FDT_MAGIC = 0xD00DFEED


class ComposeError(ValueError):
    """Raised when stage2 composition inputs fail validation."""


def _sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def _sha256_file(path: Path) -> str:
    return _sha256_bytes(path.read_bytes())


def _validate_dtb(dtb_bytes: bytes, name: str) -> None:
    if len(dtb_bytes) < 40:
        raise ComposeError(f"{name}: too small to be a valid FDT ({len(dtb_bytes)} bytes)")
    magic, totalsize = struct.unpack(">II", dtb_bytes[:8])
    if magic != FDT_MAGIC:
        raise ComposeError(f"{name}: bad FDT magic 0x{magic:08x} (expected 0x{FDT_MAGIC:08x})")
    if totalsize > len(dtb_bytes):
        raise ComposeError(f"{name}: truncated FDT (header totalsize={totalsize}, actual={len(dtb_bytes)})")


def compose_direct_boot_bin(
    *,
    ghidora_bin: Path,
    dtb: Path,
    variables_text: str,
    out_path: Path,
) -> dict[str, Any]:
    """Compose ghidora.bin + dtb + boot variables (no u-boot) and return provenance."""
    base = ghidora_bin.read_bytes()
    if not base:
        raise ComposeError(f"{ghidora_bin}: empty binary")
    dtb_bytes = dtb.read_bytes()
    _validate_dtb(dtb_bytes, dtb.name)

    var_lines = [ln.strip() for ln in variables_text.splitlines() if ln.strip()]
    var_blob = "".join(f"{ln}\n" for ln in var_lines).encode("utf-8")

    composed = base + dtb_bytes + var_blob
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(composed)

    provenance = {
        "schema": 1,
        "mode": "ghidora-direct-no-uboot",
        "parts": [
            {
                "kind": "ghidora",
                "name": ghidora_bin.name,
                "offset": 0,
                "size": len(base),
                "sha256": _sha256_bytes(base),
            },
            {
                "kind": "dtb",
                "name": dtb.name,
                "offset": len(base),
                "size": len(dtb_bytes),
                "sha256": _sha256_bytes(dtb_bytes),
            },
        ],
        "variables": var_lines,
        "variables_sha256": _sha256_bytes(var_blob),
        "size": len(composed),
        "sha256": _sha256_bytes(composed),
    }
    out_path.with_suffix(out_path.suffix + ".json").write_text(
        json.dumps(provenance, indent=2) + "\n"
    )
    return provenance


def build_esp_manifest_v1(
    *,
    generation: int,
    previous_generation: int | None,
    esp_partuuid: str,
    kernel_path: Path,
    dtb_path: Path,
    initramfs_path: Path,
    bootargs: str = "console=tty0 debug earlycon clk_ignore_unused pd_ignore_unused",
) -> dict[str, Any]:
    """Construct a v1 Boot Manifest covering android, android-recovery, and android-smoke."""
    k_art = {
        "path": "evox/Image",
        "size_bytes": kernel_path.stat().st_size,
        "sha256": _sha256_file(kernel_path),
    }
    d_art = {
        "path": "evox/j313.dtb",
        "size_bytes": dtb_path.stat().st_size,
        "sha256": _sha256_file(dtb_path),
    }
    i_art = {
        "path": "evox/initramfs-fox.img",
        "size_bytes": initramfs_path.stat().st_size,
        "sha256": _sha256_file(initramfs_path),
    }

    manifest = {
        "schema_version": 1,
        "generation": generation,
        "previous_generation": previous_generation,
        "esp_partuuid": esp_partuuid.upper(),
        "default_entry": "android",
        "timeout_ms": 3000,
        "entries": [
            {
                "id": "android",
                "label": "Evolution X",
                "kind": "android",
                "backend": "ghidora-direct",
                "enabled": True,
                "bootargs": bootargs,
                "artifacts": {"kernel": k_art, "dtb": d_art, "initramfs": i_art},
            },
            {
                "id": "android-recovery",
                "label": "OrangeFox",
                "kind": "android-recovery",
                "backend": "ghidora-direct",
                "enabled": True,
                "bootargs": f"{bootargs} androidboot.mode=recovery",
                "artifacts": {"kernel": k_art, "dtb": d_art, "initramfs": i_art},
            },
            {
                "id": "android-smoke",
                "label": "Smoke Test",
                "kind": "android-smoke",
                "backend": "ghidora-direct",
                "enabled": True,
                "bootargs": f"{bootargs} init=/bin/sh",
                "artifacts": {"kernel": k_art, "dtb": d_art},
            },
        ],
    }
    validate_manifest(manifest)
    return manifest


def stage_esp_bundle(
    *,
    esp_root: Path,
    ghidora_bin: Path,
    kernel_path: Path,
    dtb_path: Path,
    initramfs_path: Path,
    esp_partuuid: str,
    generation: int = 1,
    previous_generation: int | None = None,
    bootargs: str = "console=tty0 debug earlycon clk_ignore_unused pd_ignore_unused",
    initramfs_esp_path: str = "evox/initramfs-android.img",
) -> dict[str, Any]:
    """Compose boot.bin (no u-boot) + stage a verified generation onto esp_root."""
    vars_text = (
        f"boot={esp_partuuid.lower()};evox/Image;evox/j313.dtb;{initramfs_esp_path}\n"
        f"chosen.bootargs={bootargs}\n"
    )
    prov = compose_direct_boot_bin(
        ghidora_bin=ghidora_bin,
        dtb=dtb_path,
        variables_text=vars_text,
        out_path=esp_root / "EFI" / "boot.bin",
    )

    # Stage source tree for transactional verification
    src_tmp = esp_root / ".stage-src"
    (src_tmp / "evox").mkdir(parents=True, exist_ok=True)
    shutil.copy2(kernel_path, src_tmp / "evox" / "Image")
    shutil.copy2(dtb_path, src_tmp / "evox" / "j313.dtb")
    shutil.copy2(initramfs_path, src_tmp / "evox" / initramfs_esp_path.split("/")[-1])

    manifest = build_esp_manifest_v1(
        generation=generation,
        previous_generation=previous_generation,
        esp_partuuid=esp_partuuid,
        kernel_path=kernel_path,
        dtb_path=dtb_path,
        initramfs_path=initramfs_path,
        bootargs=bootargs,
    )
    try:
        stage_generation(esp_root, manifest, src_tmp)
    finally:
        shutil.rmtree(src_tmp, ignore_errors=True)

    return {"boot_bin": prov, "manifest": manifest}


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Compose u-boot-free Ghidora stage2 + ESP bundle")
    ap.add_argument("--ghidora-bin", type=Path, required=True)
    ap.add_argument("--kernel", type=Path, required=True)
    ap.add_argument("--dtb", type=Path, required=True)
    ap.add_argument("--initramfs", type=Path, required=True)
    ap.add_argument("--esp-partuuid", required=True)
    ap.add_argument("--esp-out", type=Path, required=True)
    ap.add_argument("--generation", type=int, default=1)
    args = ap.parse_args(argv)

    res = stage_esp_bundle(
        esp_root=args.esp_out,
        ghidora_bin=args.ghidora_bin,
        kernel_path=args.kernel,
        dtb_path=args.dtb,
        initramfs_path=args.initramfs,
        esp_partuuid=args.esp_partuuid,
        generation=args.generation,
    )
    print(json.dumps({"boot_bin_sha256": res["boot_bin"]["sha256"], "generation": args.generation}, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
