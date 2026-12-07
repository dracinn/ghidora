# SPDX-License-Identifier: MIT
"""Unit tests for Ghidora v1 interface validators (manifest, registry, boot log)."""

import hashlib
from pathlib import Path
import tempfile
import unittest

from tools.ghidora_validate import (
    ValidationError,
    validate_boot_log,
    validate_manifest,
    validate_registry,
)

UUID1 = "73C6E1CE-C727-4373-A9BC-48842A6DD3A8"
UUID2 = "12EE79CD-3A83-4E82-9D0E-25B26AED4738"
SHA_A = "a" * 64
SHA_B = "b" * 64


def sample_manifest():
    return {
        "schema_version": 1,
        "generation": 2,
        "previous_generation": 1,
        "esp_partuuid": UUID1,
        "default_entry": "android",
        "timeout_ms": 5000,
        "entries": [
            {
                "id": "android",
                "label": "Evolution X",
                "kind": "android",
                "backend": "ghidora-direct",
                "enabled": True,
                "bootargs": "console=tty0 debug earlycon",
                "artifacts": {
                    "kernel": {"path": "evox/Image", "size_bytes": 1024, "sha256": SHA_A},
                    "dtb": {"path": "evox/j313.dtb", "size_bytes": 512, "sha256": SHA_B},
                },
            },
            {
                "id": "android-recovery",
                "label": "OrangeFox",
                "kind": "android-recovery",
                "backend": "ghidora-direct",
                "artifacts": {
                    "kernel": {"path": "evox/Image", "size_bytes": 1024, "sha256": SHA_A},
                    "dtb": {"path": "evox/j313.dtb", "size_bytes": 512, "sha256": SHA_B},
                    "initramfs": {"path": "evox/initramfs-fox.img", "size_bytes": 2048, "sha256": SHA_A},
                },
            },
        ],
    }


def sample_registry():
    return {
        "schema_version": 1,
        "updated_at": "2026-12-06T22:00:00Z",
        "device": {"model": "MacBookAir10,1", "board": "j313", "soc": "t8103"},
        "esp": {"partuuid": UUID1, "size_bytes": 500_000_000},
        "reserved_free_bytes": 23_100_000_000,
        "environments": [
            {
                "id": "android-evox",
                "os_family": "android",
                "label": "Evolution X",
                "state": "installed",
                "dynamic_allocation": True,
                "partitions": [
                    {"role": "root", "partuuid": UUID2, "fs": "ext4", "size_bytes": 31_865_782_272}
                ],
            }
        ],
    }


class TestManifestValidation(unittest.TestCase):
    def test_valid_manifest(self):
        validate_manifest(sample_manifest())

    def test_rejects_unknown_default_entry(self):
        m = sample_manifest()
        m["default_entry"] = "nonexistent"
        with self.assertRaises(ValidationError):
            validate_manifest(m)

    def test_rejects_bad_previous_generation(self):
        m = sample_manifest()
        m["previous_generation"] = 2
        with self.assertRaises(ValidationError):
            validate_manifest(m)

    def test_rejects_path_traversal(self):
        m = sample_manifest()
        m["entries"][0]["artifacts"]["kernel"]["path"] = "../escape"
        with self.assertRaises(ValidationError):
            validate_manifest(m)

    def test_on_disk_digest_verification_and_tamper_detection(self):
        with tempfile.TemporaryDirectory() as td:
            esp = Path(td)
            (esp / "evox").mkdir()
            kdata = b"kernel-payload-bytes"
            ddata = b"dtb-payload"
            (esp / "evox/Image").write_bytes(kdata)
            (esp / "evox/j313.dtb").write_bytes(ddata)

            m = sample_manifest()
            m["entries"] = [m["entries"][0]]
            m["entries"][0]["artifacts"]["kernel"] = {
                "path": "evox/Image",
                "size_bytes": len(kdata),
                "sha256": hashlib.sha256(kdata).hexdigest(),
            }
            m["entries"][0]["artifacts"]["dtb"] = {
                "path": "evox/j313.dtb",
                "size_bytes": len(ddata),
                "sha256": hashlib.sha256(ddata).hexdigest(),
            }
            validate_manifest(m, esp_root=esp)

            # Tamper with kernel on disk -> must fail digest check
            (esp / "evox/Image").write_bytes(b"kernel-payload-TAMPR")
            with self.assertRaises(ValidationError):
                validate_manifest(m, esp_root=esp)


class TestRegistryValidation(unittest.TestCase):
    def test_valid_registry(self):
        validate_registry(sample_registry())

    def test_rejects_bsd_device_name_as_partuuid(self):
        r = sample_registry()
        r["environments"][0]["partitions"][0]["partuuid"] = "disk0s7"
        with self.assertRaises(ValidationError):
            validate_registry(r)


class TestBootLogValidation(unittest.TestCase):
    def test_valid_log(self):
        lines = [
            '{"v":1,"seq":1,"gen":2,"event":"boot_start","status":"ok"}',
            '{"v":1,"seq":2,"gen":2,"event":"handoff","entry":"android","status":"ok"}',
        ]
        self.assertEqual(validate_boot_log(lines), 2)

    def test_rejects_non_monotonic_seq(self):
        lines = [
            '{"v":1,"seq":5,"gen":2,"event":"boot_start","status":"ok"}',
            '{"v":1,"seq":5,"gen":2,"event":"handoff","status":"ok"}',
        ]
        with self.assertRaises(ValidationError):
            validate_boot_log(lines)

    def test_rejects_recoveryos_interaction_d4(self):
        lines = [
            '{"v":1,"seq":1,"gen":2,"event":"error","status":"warn","detail":"imported from RecoveryOS"}',
        ]
        with self.assertRaises(ValidationError):
            validate_boot_log(lines)


if __name__ == "__main__":
    unittest.main()
