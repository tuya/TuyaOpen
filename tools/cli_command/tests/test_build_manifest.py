#!/usr/bin/env python3
# coding=utf-8
import importlib.util
import json
import os
import shutil
import tempfile
import unittest

from tools.cli_command.util_build_manifest import (
    ARTIFACTS_DIR_NAME,
    MANIFEST_FILENAME,
    format_manifest_summary,
    load_build_manifest,
    manifest_path_for,
    prune_stale_artifacts_dir,
    validate_manifest,
)


def _write(path: str, content: str) -> None:
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(content)


def _write_bytes(path: str, data: bytes) -> None:
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def _valid_manifest() -> dict:
    return {
        "schemaVersion": 1,
        "generatedAt": "2026-12-23T10:00:00Z",
        "project": {
            "name": "demo_app",
            "version": "1.0.0",
            "platform": "T5AI",
            "chip": "bk7258",
            "targetType": "mcu",
            "productLine": "tuyaopen",
        },
        "artifacts": [
            {
                "role": "QIO",
                "path": "demo_app_QIO_1.0.0.bin",
                "sizeBytes": 4,
                "capacityBytes": 8388608,
            },
        ],
        "symbols": [
            {
                "core": "cp",
                "elf": "artifacts/demo_app_cp_1.0.0.elf",
                "map": "artifacts/demo_app_cp_1.0.0.map",
            }
        ],
        "flashPlan": {
            "device": "T5AI",
            "defaultMode": "qio",
            "modes": {
                "qio": [
                    {
                        "name": "all",
                        "path": "demo_app_QIO_1.0.0.bin",
                        "offset": 0,
                        "sizeBytes": 4,
                    }
                ]
            },
        },
        "flash": {
            "totalBytes": 8388608,
            "source": "auto_partitions.csv+app_memory.txt",
            "partitions": [
                {"name": "primary_bootloader", "offset": 0, "sizeBytes": 69632, "usableBytes": 65536, "type": "boot"},
                {"name": "primary_cp_app", "offset": 69632, "sizeBytes": 1114112, "usableBytes": 1048576, "usedBytes": 965236, "type": "app", "core": "cp"},
            ],
        },
        "memory": {
            "source": "linker_memory_usage",
            "summary": {
                "sram": {"usedBytes": 200000, "totalBytes": 655360},
                "psram": {"usedBytes": 0, "totalBytes": 16777216},
            },
            "regions": [
                {"name": "CP RAM", "kind": "sram", "core": "cp", "usedBytes": 120000, "totalBytes": 245504},
                {"name": "AP RAM", "kind": "sram", "core": "ap", "usedBytes": 80000, "totalBytes": 342016},
            ],
        },
    }


class TestUtilBuildManifest(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.root, True)

    def _populate_files(self):
        _write_bytes(os.path.join(self.root, "demo_app_QIO_1.0.0.bin"), b"1234")
        _write_bytes(os.path.join(self.root, ARTIFACTS_DIR_NAME, "demo_app_cp_1.0.0.elf"), b"elf")
        _write(os.path.join(self.root, ARTIFACTS_DIR_NAME, "demo_app_cp_1.0.0.map"), "map")

    def test_missing_manifest_is_silent_noop(self):
        manifest, errors = load_build_manifest(self.root, expected_name="demo_app", expected_version="1.0.0")
        self.assertIsNone(manifest)
        self.assertEqual(errors, [])

    def test_valid_manifest_loads_and_formats_summary(self):
        self._populate_files()
        data = _valid_manifest()
        data["futureExtension"] = {"kept": True}  # forward-compat unknown field
        _write(manifest_path_for(self.root), json.dumps(data))

        manifest, errors = load_build_manifest(self.root, expected_name="demo_app", expected_version="1.0.0")
        self.assertEqual(errors, [])
        self.assertIsNotNone(manifest)

        summary = format_manifest_summary(manifest, self.root)
        self.assertIn("BUILD MANIFEST", summary)
        self.assertIn("primary_cp_app", summary)
        self.assertIn("92.1%", summary)
        self.assertIn("[!]", summary)
        self.assertIn("CP RAM", summary)
        self.assertIn("PSRAM", summary)

    def test_rejects_path_traversal_and_missing_files(self):
        self._populate_files()
        data = _valid_manifest()
        data["artifacts"][0]["path"] = "../outside.bin"
        data["symbols"][0]["elf"] = "/abs/path.elf"
        data["symbols"][0]["map"] = "artifacts/missing.map"

        ok, errors = validate_manifest(data, self.root)
        self.assertFalse(ok)
        joined = "\n".join(errors)
        self.assertIn("artifacts[0].path", joined)
        self.assertIn("symbols[0].elf", joined)
        self.assertIn("symbols[0].map", joined)

    def test_rejects_overlapping_and_overflowing_partitions(self):
        self._populate_files()
        data = _valid_manifest()
        data["flash"]["totalBytes"] = 100000
        data["flash"]["partitions"] = [
            {"name": "p1", "offset": 0, "sizeBytes": 60000, "type": "boot"},
            {"name": "p2", "offset": 50000, "sizeBytes": 60000, "type": "app"},
        ]
        ok, errors = validate_manifest(data, self.root)
        self.assertFalse(ok)
        joined = "\n".join(errors)
        self.assertIn("overlaps", joined)
        self.assertIn("exceeds flash.totalBytes", joined)

    def test_rejects_stale_project_name_or_version_and_prunes(self):
        self._populate_files()
        data = _valid_manifest()
        _write(manifest_path_for(self.root), json.dumps(data))

        manifest, errors = load_build_manifest(self.root, expected_name="demo_app", expected_version="2.0.0")
        self.assertIsNone(manifest)
        self.assertTrue(any("stale manifest" in e for e in errors))

        self.assertFalse(prune_stale_artifacts_dir(self.root, "demo_app", "1.0.0"))
        self.assertTrue(os.path.isdir(os.path.join(self.root, ARTIFACTS_DIR_NAME)))

        self.assertTrue(prune_stale_artifacts_dir(self.root, "demo_app", "2.0.0"))
        self.assertFalse(os.path.exists(os.path.join(self.root, ARTIFACTS_DIR_NAME)))

    def test_rejects_bool_schema_version_and_invalid_generated_at(self):
        self._populate_files()
        data = _valid_manifest()
        data["schemaVersion"] = True
        data["generatedAt"] = "yesterday"

        ok, errors = validate_manifest(data, self.root)
        self.assertFalse(ok)
        joined = "\n".join(errors)
        self.assertIn("schemaVersion", joined)
        self.assertIn("generatedAt", joined)

    def test_rejects_symlink_escaping_output_root(self):
        self._populate_files()
        outside_dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, outside_dir, True)
        outside_file = os.path.join(outside_dir, "secret.bin")
        _write_bytes(outside_file, b"abcd")

        escape_link = os.path.join(self.root, "artifacts", "escape.bin")
        try:
            os.symlink(outside_file, escape_link)
        except (OSError, NotImplementedError):
            self.skipTest("symlinks unavailable in test environment")

        data = _valid_manifest()
        data["artifacts"][0]["path"] = "artifacts/escape.bin"

        ok, errors = validate_manifest(data, self.root)
        self.assertFalse(ok)
        self.assertTrue(any("escapes output_root" in e for e in errors))


class TestT5ManifestGenerator(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.tmp, True)

        sdk_root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
        mod_path = os.path.join(sdk_root, "platform", "T5AI", "tools", "build_manifest.py")
        if not os.path.isfile(mod_path):
            self.skipTest("platform/T5AI not checked out")
        spec = importlib.util.spec_from_file_location("t5_build_manifest", mod_path)
        self.mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.mod)

    def test_generates_valid_dual_core_manifest_without_double_counting_sram(self):
        out_dir = os.path.join(self.tmp, "out")
        cp_dir = os.path.join(self.tmp, "build_cp")
        ap_dir = os.path.join(self.tmp, "build_ap")
        part_csv = os.path.join(self.tmp, "auto_partitions.csv")
        ram_csv = os.path.join(self.tmp, "ram_regions.csv")

        _write_bytes(os.path.join(out_dir, "demo_QIO_1.0.0.bin"), b"\x00" * 5152768)
        _write_bytes(os.path.join(out_dir, "demo_UA_1.0.0.bin"), b"\x01" * 1792628)
        _write_bytes(os.path.join(out_dir, "demo_UG_1.0.0.bin"), b"\x02" * 1204512)
        # Simulate upstream tuya_package.py having copied app.{elf,map} into debug/
        _write_bytes(os.path.join(out_dir, "debug", "bk7258", "app.elf"), b"CPELF_DEBUG")
        _write(os.path.join(out_dir, "debug", "bk7258", "app.map"), "\n".join([
            "Memory Configuration",
            "Name             Origin             Length             Attributes",
            "FLASH            0x0000000002020000 0x0000000000100000 xr",
            "IRAM             0x0000000008063800 0x000000000003bf00 xr",
            "RAM              0x0000000028063800 0x000000000003bf00 xrw",
            "SWAP             0x000000002809f800 0x0000000000000800 xrw",
            "*default*        0x0000000000000000 0xffffffffffffffff",
        ]))

        _write(part_csv, "\n".join([
            "#Name,Offset,Size,Type,Read,Write",
            "primary_bootloader,         ,   68k,   code,TRUE,FALSE",
            "primary_tuyaboot,           ,   68k,   code,TRUE,FALSE",
            "primary_cp_app,             ,   1088k,  code,TRUE,FALSE",
            "primary_ap_app,             ,   3808k,  code,TRUE,FALSE",
            "ota,                        ,   2940K,  data,TRUE,TRUE",
            "ota_mgr,                    ,   8K,     data,TRUE,TRUE",
            "usr_config,                 ,   8K,     data,TRUE,TRUE",
            "tuya_data,          0x7cd000,   196K,   data,TRUE,TRUE",
            "sys_rf,             0x7fe000,   4k,     data,TRUE,TRUE",
            "sys_net,            0x7ff000,   4k,     data,TRUE,TRUE",
        ]))
        _write(ram_csv, "\n".join([
            "PSRAM_CAPCAITY_SIZE=16M",
            "#Name, Type, Offset, Size",
            "AP_SPINLOCK, SRAM, 0x28000000, 0x010000",
            "AP_RAM,      SRAM,           , 0x053800",
            "CP_RAM,      SRAM,           , 0x03BF00",
            "PWR_MNG,     SRAM,           , 0x000100",
            "SWAP,        SRAM,           , 0x000800",
        ]))

        _write_bytes(os.path.join(cp_dir, "app.elf"), b"CPELF")
        _write(os.path.join(cp_dir, "app.map"), "\n".join([
            "Memory Configuration",
            "Name             Origin             Length             Attributes",
            "FLASH            0x0000000002020000 0x0000000000100000 xr",
            "IRAM             0x0000000008063800 0x000000000003bf00 xr",
            "RAM              0x0000000028063800 0x000000000003bf00 xrw",
            "SWAP             0x000000002809f800 0x0000000000000800 xrw",
            "*default*        0x0000000000000000 0xffffffffffffffff",
        ]))
        _write(os.path.join(cp_dir, "app_memory.txt"), "\n".join([
            "Memory region         Used Size  Region Size  %age Used",
            "           FLASH:      965236 B         1 MB     92.05%",
            "            IRAM:        4872 B     245504 B      1.98%",
            "             RAM:      123772 B     245504 B     50.42%",
            "            SWAP:          2 KB         2 KB    100.00%",
            "      PSRAM_HEAP:          0 GB       256 KB      0.00%",
        ]))
        _write(os.path.join(cp_dir, "size_map_total.csv"), "\n".join([
            "flash,ram,text,code,rodata,data,bss,dec,hex,filename",
            "12000,3000,11000,9000,2000,1000,2000,14000,`36b0,/opt/toolchain/lib/libcp_wifi.a",
        ]))

        _write_bytes(os.path.join(ap_dir, "app.elf"), b"APELF")
        _write(os.path.join(ap_dir, "app.map"), "\n".join([
            "Memory Configuration",
            "Name             Origin             Length             Attributes",
            "FLASH            0x0000000002120000 0x0000000000380000 xr",
            "SPINLOCK         0x0000000028000000 0x0000000000010000 xrw",
            "RAM              0x0000000028010000 0x0000000000053800 xrw",
            "SWAP             0x000000002809f800 0x0000000000000800 xrw",
            "*default*        0x0000000000000000 0xffffffffffffffff",
        ]))
        _write(os.path.join(ap_dir, "app_memory.txt"), "\n".join([
            "Memory region         Used Size  Region Size  %age Used",
            "           FLASH:        836 KB      3584 KB     23.33%",
            "            IRAM:        1672 B       334 KB      0.49%",
            "        SPINLOCK:       46112 B        64 KB     70.36%",
            "             RAM:       65084 B       334 KB     19.03%",
            "            SWAP:          2 KB         2 KB    100.00%",
            "      PSRAM_HEAP:          0 GB      8832 KB      0.00%",
        ]))
        _write(os.path.join(ap_dir, "size_map_total.csv"), "\n".join([
            "flash,ram,text,code,rodata,data,bss,dec,hex,filename",
            "85415,6920,84795,71462,13333,620,6300,91715,`16643,armino/driver/libdriver.a",
        ]))

        mpath = self.mod.generate_t5_build_manifest(
            output_path=out_dir,
            app_name="demo",
            version="1.0.0",
            chip="bk7258",
            partition_csv=part_csv,
            ram_regions_csv=ram_csv,
            cp_build_dir=cp_dir,
            ap_build_dir=ap_dir,
            board="TUYA_T5AI_CORE",
            framework="base",
        )
        self.assertEqual(mpath, manifest_path_for(out_dir))

        # Validate through SDK main repo's strict Schema v1 validator
        manifest, errors = load_build_manifest(out_dir, expected_name="demo", expected_version="1.0.0")
        self.assertEqual(errors, [])
        self.assertIsNotNone(manifest)

        # Flash layout exactness
        self.assertEqual(manifest["flash"]["totalBytes"], 8 * 1024 * 1024)
        parts_by_name = {p["name"]: p for p in manifest["flash"]["partitions"]}
        self.assertEqual(parts_by_name["primary_cp_app"]["usableBytes"], 1024 * 1024)
        self.assertEqual(parts_by_name["primary_cp_app"]["usedBytes"], 965236)
        self.assertEqual(parts_by_name["primary_ap_app"]["usableBytes"], 3584 * 1024)
        self.assertEqual(parts_by_name["primary_ap_app"]["usedBytes"], 836 * 1024)
        self.assertEqual(parts_by_name["tuya_data"]["offset"], 0x7CD000)

        # SRAM summary does NOT double-count IRAM or SWAP
        sram = manifest["memory"]["summary"]["sram"]
        self.assertEqual(sram["totalBytes"], 640 * 1024)
        self.assertEqual(sram["usedBytes"], 123772 + 65084 + 46112 + 2048)
        self.assertEqual(manifest["memory"]["summary"]["psram"]["totalBytes"], 16 * 1024 * 1024)

        # SWAP emitted once
        swap_regions = [r for r in manifest["memory"]["regions"] if r["name"] == "SWAP"]
        self.assertEqual(len(swap_regions), 1)

        # Symbols cleanly named under artifacts/ and moved out of debug/ (no duplication)
        self.assertEqual(len(manifest["symbols"]), 2)
        self.assertEqual(manifest["symbols"][0]["elf"], "artifacts/demo_cp_1.0.0.elf")
        self.assertEqual(manifest["symbols"][1]["map"], "artifacts/demo_ap_1.0.0.map")
        self.assertFalse(os.path.exists(os.path.join(out_dir, "debug", "bk7258", "app.elf")))
        self.assertFalse(os.path.exists(os.path.join(out_dir, "debug", "bk7258", "app.map")))

        # Host paths stripped from module names
        self.assertEqual(manifest["modules"]["items"][0]["name"], "libdriver.a")
        self.assertEqual(manifest["modules"]["items"][1]["name"], "libcp_wifi.a")


if __name__ == "__main__":
    unittest.main()
