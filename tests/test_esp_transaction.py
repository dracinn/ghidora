# SPDX-License-Identifier: MIT
"""Host tests for Ghidora transactional ESP updater, rollback, and dd-roundtrip proof."""

import hashlib
import json
from pathlib import Path
import tempfile
import unittest

from tools.esp_transaction import (
    ACTIVE_MANIFEST_REL,
    LOG_REL,
    TransactionError,
    dd_roundtrip_verify,
    rollback_generation,
    stage_generation,
)
from tools.ghidora_validate import validate_boot_log

UUID1 = "73C6E1CE-C727-4373-A9BC-48842A6DD3A8"


def _make_source(root: Path, kernel_bytes: bytes, dtb_bytes: bytes, gen: int, prev: int | None):
    (root / "evox").mkdir(parents=True, exist_ok=True)
    (root / "evox/Image").write_bytes(kernel_bytes)
    (root / "evox/j313.dtb").write_bytes(dtb_bytes)
    return {
        "schema_version": 1,
        "generation": gen,
        "previous_generation": prev,
        "esp_partuuid": UUID1,
        "default_entry": "android",
        "entries": [
            {
                "id": "android",
                "label": "Evolution X",
                "kind": "android",
                "backend": "ghidora-direct",
                "artifacts": {
                    "kernel": {
                        "path": "evox/Image",
                        "size_bytes": len(kernel_bytes),
                        "sha256": hashlib.sha256(kernel_bytes).hexdigest(),
                    },
                    "dtb": {
                        "path": "evox/j313.dtb",
                        "size_bytes": len(dtb_bytes),
                        "sha256": hashlib.sha256(dtb_bytes).hexdigest(),
                    },
                },
            }
        ],
    }


class TestEspTransaction(unittest.TestCase):
    def test_stage_upgrade_and_rollback(self):
        with tempfile.TemporaryDirectory() as td:
            base = Path(td)
            esp = base / "esp"
            src1 = base / "src1"
            src2 = base / "src2"
            esp.mkdir()

            m1 = _make_source(src1, b"kernel-v1", b"dtb-v1", gen=1, prev=None)
            stage_generation(esp, m1, src1)
            active = json.loads((esp / ACTIVE_MANIFEST_REL).read_text())
            self.assertEqual(active["generation"], 1)

            m2 = _make_source(src2, b"kernel-v2", b"dtb-v2", gen=2, prev=1)
            stage_generation(esp, m2, src2)
            active = json.loads((esp / ACTIVE_MANIFEST_REL).read_text())
            self.assertEqual(active["generation"], 2)

            # Roll back 2 -> 1
            rolled = rollback_generation(esp)
            self.assertEqual(rolled, 1)
            active = json.loads((esp / ACTIVE_MANIFEST_REL).read_text())
            self.assertEqual(active["generation"], 1)

            # Central boot log has 3 valid monotonic records
            lines = (esp / LOG_REL).read_text().splitlines()
            self.assertEqual(validate_boot_log(lines), 3)

    def test_tampered_source_aborts_without_mutating_active(self):
        with tempfile.TemporaryDirectory() as td:
            base = Path(td)
            esp = base / "esp"
            src1 = base / "src1"
            src2 = base / "src2"
            esp.mkdir()

            m1 = _make_source(src1, b"kernel-v1", b"dtb-v1", gen=1, prev=None)
            stage_generation(esp, m1, src1)

            m2 = _make_source(src2, b"kernel-v2", b"dtb-v2", gen=2, prev=1)
            # Tamper with source file after manifest creation
            (src2 / "evox/Image").write_bytes(b"TAMPERED!")
            with self.assertRaises(TransactionError):
                stage_generation(esp, m2, src2)

            # Active manifest must still be generation 1
            active = json.loads((esp / ACTIVE_MANIFEST_REL).read_text())
            self.assertEqual(active["generation"], 1)
            self.assertFalse((esp / "ghidora/gen/2").exists())

    def test_dd_roundtrip_verify_4k_aligned(self):
        with tempfile.TemporaryDirectory() as td:
            base = Path(td)
            img = base / "esp.img"
            target = base / "disk-sim.img"
            payload = (b"GHIDORA-ESP-DATA" * 256) * 4  # 16 KiB, 4K aligned
            img.write_bytes(payload)
            digest = dd_roundtrip_verify(img, target, block_size=4096)
            self.assertEqual(digest, hashlib.sha256(payload).hexdigest())
            self.assertEqual(target.read_bytes(), payload)

    def test_dd_roundtrip_rejects_unaligned_image(self):
        with tempfile.TemporaryDirectory() as td:
            base = Path(td)
            img = base / "bad.img"
            img.write_bytes(b"not-4k-aligned")
            with self.assertRaises(TransactionError):
                dd_roundtrip_verify(img, base / "out.img")


if __name__ == "__main__":
    unittest.main()
