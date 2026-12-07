# SPDX-License-Identifier: MIT
"""Host tests for u-boot-free Ghidora stage2 composer and ESP manifest bundler."""

import json
from pathlib import Path
import struct
import tempfile
import unittest

from tools.ghidora_compose import ComposeError, compose_direct_boot_bin, stage_esp_bundle
from tools.ghidora_validate import validate_manifest

UUID1 = "73C6E1CE-C727-4373-A9BC-48842A6DD3A8"


def _minimal_fdt() -> bytes:
    header = struct.pack(">10I", 0xD00DFEED, 64, 40, 56, 40, 17, 16, 0, 8, 16)
    return header + bytes(24)


class TestGhidoraCompose(unittest.TestCase):
    def test_compose_direct_has_no_uboot_and_is_deterministic(self):
        with tempfile.TemporaryDirectory() as td:
            base = Path(td)
            gbin = base / "ghidora.bin"
            dtb = base / "j313.dtb"
            gbin.write_bytes(b"GHIDORA-RUNTIME-BYTES")
            dtb.write_bytes(_minimal_fdt())

            p1 = compose_direct_boot_bin(
                ghidora_bin=gbin,
                dtb=dtb,
                variables_text="chosen.bootargs=debug\n",
                out_path=base / "out1.bin",
            )
            p2 = compose_direct_boot_bin(
                ghidora_bin=gbin,
                dtb=dtb,
                variables_text="chosen.bootargs=debug\n",
                out_path=base / "out2.bin",
            )
            self.assertEqual(p1["sha256"], p2["sha256"])
            self.assertEqual(p1["mode"], "ghidora-direct-no-uboot")
            self.assertEqual([p["kind"] for p in p1["parts"]], ["ghidora", "dtb"])

    def test_rejects_invalid_dtb_magic(self):
        with tempfile.TemporaryDirectory() as td:
            base = Path(td)
            gbin = base / "ghidora.bin"
            dtb = base / "bad.dtb"
            gbin.write_bytes(b"GHIDORA")
            dtb.write_bytes(b"NOT_AN_FDT" * 10)
            with self.assertRaises(ComposeError):
                compose_direct_boot_bin(
                    ghidora_bin=gbin,
                    dtb=dtb,
                    variables_text="",
                    out_path=base / "out.bin",
                )

    def test_stage_esp_bundle_end_to_end(self):
        with tempfile.TemporaryDirectory() as td:
            base = Path(td)
            gbin = base / "ghidora.bin"
            kern = base / "Image"
            dtb = base / "j313.dtb"
            initrd = base / "initramfs-fox.img"
            esp = base / "esp"

            gbin.write_bytes(b"GHIDORA-BIN-PAYLOAD")
            kern.write_bytes(b"KERNEL-IMAGE-BYTES")
            dtb.write_bytes(_minimal_fdt())
            initrd.write_bytes(b"INITRAMFS-FOX-BYTES")

            res = stage_esp_bundle(
                esp_root=esp,
                ghidora_bin=gbin,
                kernel_path=kern,
                dtb_path=dtb,
                initramfs_path=initrd,
                esp_partuuid=UUID1,
            )
            self.assertTrue((esp / "EFI" / "boot.bin").is_file())
            self.assertTrue((esp / "ghidora" / "manifest.v1.json").is_file())
            active = json.loads((esp / "ghidora" / "manifest.v1.json").read_text())
            validate_manifest(active, esp_root=esp / "ghidora" / "gen" / "1")
            self.assertEqual([e["id"] for e in active["entries"]], ["android", "android-recovery", "android-smoke"])
            self.assertEqual(res["manifest"]["generation"], 1)


if __name__ == "__main__":
    unittest.main()
