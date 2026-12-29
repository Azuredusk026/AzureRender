"""Check the launch boundary with a synthetic private Room and no device."""

from pathlib import Path
from tempfile import TemporaryDirectory
import json
import unittest
from unittest.mock import patch

from . import room_quality_preview as preview
from .room_graphics_restart import AA, SAMPLES, TIER


class RoomQualityPreviewTest(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        root = Path(temp.name).resolve()
        self.project = root / "p"
        self.profile = root / "save"
        (self.project / "assets").mkdir(parents=True)
        self.profile.mkdir()
        self.token = "quality-" + "a" * 32
        self.receipt = {"initialTier": 1, "projectId": self.token}
        (self.project / preview.ENTRY).write_text(json.dumps({
            "schemaVersion": 1, "id": self.token, "startupScene": "assets:/boot.azurelevel"}), encoding="utf8")
        (self.project / preview.SCRIPT).write_text("quality, percent, optionsLocale = 1, 100, nil", encoding="utf8")

    def test_host_marker_is_pinned_only_once(self):
        host = self.project / "host"
        player = host / "runtime/bin/AzurePlayer.exe"
        marker = host / preview.MARKER
        digest = "a" * 64
        for files in ({str(player): "b" * 64}, {str(marker): digest, str(player): "b" * 64}):
            self.assertEqual(preview.deployment_inputs(host, files, digest), {player: "b" * 64, marker: digest})
        for files in ({str(marker): "c" * 64}, {str(self.project / "external.dll"): digest},
                      {str(host / "../bad"): digest}):
            with self.assertRaises(ValueError):
                preview.deployment_inputs(host, files, digest)

    def test_declared_budget_and_explicit_reserve(self):
        data = {"allowed": True, "plannedBytes": 64, "freeBytes": 64, "usedBytes": 16, "reserveBytes": 0}
        preview.validate_budget(data, 64, run_limit=80)
        preview.validate_budget(dict(data, freeBytes=96, reserveBytes=32), 64)
        for field, value in (("plannedBytes", 63), ("usedBytes", True), ("usedBytes", 17), ("freeBytes", 63),
                             ("reserveBytes", 1), ("reserveBytes", -1), ("allowed", False), ("allowed", 1)):
            with self.subTest(field=field, value=value), self.assertRaises(ValueError):
                preview.validate_budget({**data, field: value}, 64, run_limit=80)
        for field in data:
            with self.subTest(missing=field), self.assertRaises(ValueError):
                preview.validate_budget({k: v for k, v in data.items() if k != field}, 64)
        for limit in (79, True, 80.0, -1):
            with self.assertRaises(ValueError):
                preview.validate_budget(data, 64, run_limit=limit)

    def test_prepare_and_install_use_explicit_budgets(self):
        snapshot = {"allowed": True, "plannedBytes": 96, "freeBytes": 96, "usedBytes": 16, "reserveBytes": 0}
        with patch.object(preview.subprocess, "check_output", return_value=json.dumps(snapshot).encode()) as call, \
                patch.object(preview, "guarded_read", return_value=b'{"plannedBytes":111}') as read:
            preview.check_allocation(Path("isolated"), 96, inside_run=False)
            read.assert_not_called()
            self.assertEqual(call.call_args.args[0][-2:], ["--planned-bytes", "96"])
            with self.assertRaises(ValueError):
                preview.check_allocation(Path("isolated"), 96, inside_run=True)
            read.return_value = b'{"plannedBytes":112}'
            preview.check_allocation(Path("isolated"), 96, inside_run=True)
            read.return_value = b'{"plannedBytes":null}'
            with self.assertRaises(ValueError):
                preview.check_allocation(Path("isolated"), 96, inside_run=True)

    def test_independent_sample_ceiling(self):
        for tier in (0, 1, 2):
            for ceiling in (1, 2, 4):
                source = {"schemaVersion": 1, "values": {TIER: tier}}
                result = preview.sample_ceiling(source, ceiling)
                values = result["values"]
                active = 1 if values.get(AA) == 1 else values.get(SAMPLES, (1, 2, 4)[tier])
                self.assertEqual(active, min(ceiling, (1, 2, 4)[tier]))
                self.assertEqual(values[TIER], tier)
                self.assertEqual(source["values"], {TIER: tier})
                self.assertNotIn("render.mainLightShadowQuality", values)
                self.assertNotIn("render.scalePercent", values)
                self.assertEqual(len(values), 1 + (ceiling < (1, 2, 4)[tier]))

    def test_cap_is_per_launch_and_preserves_saved_profile(self):
        args = self.project, self.profile, self.receipt
        slot = self.profile / ("project-" + self.token.encode().hex()) / "save-room-graphics-options.json"
        slot.parent.mkdir()
        raw = b'{"schemaVersion":1,"payload":[1,2,69]}'
        slot.write_bytes(raw)
        stamp = slot.stat().st_mtime_ns
        for ceiling, expected in ((1, {AA: 1}), (2, {SAMPLES: 2}), (4, {})):
            actual, reason = preview.preview_configuration(*args, max_msaa=ceiling)
            self.assertEqual((actual["values"], reason), ({TIER: 2, **expected}, "saved"))
        self.assertEqual(preview.preview_configuration(*args)[0]["values"], {TIER: 2})
        self.assertEqual((slot.read_bytes(), slot.stat().st_mtime_ns), (raw, stamp))

    def test_invalid_or_conflicting_sample_ceiling(self):
        for value in (True, 1.0, None, "2", -1, 0, 3, 8):
            with self.subTest(value=value), self.assertRaises(ValueError):
                preview.sample_ceiling({"values": {TIER: 2}}, value)
        for key in (AA, SAMPLES):
            self.assertRaises(ValueError, preview.sample_ceiling, {"values": {TIER: 2, key: 2}}, 1)

    def test_missing_invalid_committed(self):
        args = self.project, self.profile, self.receipt
        config, reason = preview.preview_configuration(*args)
        self.assertEqual((config["values"], reason), ({TIER: 1}, "factory-absent"))
        self.assertEqual(list(self.profile.iterdir()), [])
        slot = self.profile / ("project-" + self.token.encode().hex()) / "save-room-graphics-options.json"
        slot.parent.mkdir()
        for bad in (b"broken", b'{"schemaVersion":1,"payload":[2,2,75]}'):
            slot.write_bytes(bad)
            config, reason = preview.preview_configuration(*args)
            self.assertEqual((config["values"], reason), ({TIER: 1}, "factory-invalid"))
            self.assertEqual(slot.read_bytes(), bad)
        slot.write_bytes(b'{"schemaVersion":1,"payload":[1,2,69]}')
        before = slot.stat().st_mtime_ns
        config, reason = preview.preview_configuration(*args)
        self.assertEqual((config["values"], reason), ({TIER: 2}, "saved"))
        self.assertEqual(slot.stat().st_mtime_ns, before)

    def test_reject_inconsistent_inputs(self):
        for receipt in (dict(self.receipt, initialTier=True), dict(self.receipt, initialTier=2),
                        dict(self.receipt, projectId="not-private"),
                        dict(self.receipt, projectId="quality-" + "b" * 32)):
            with self.subTest(receipt=receipt), self.assertRaises(ValueError):
                preview.preview_configuration(self.project, self.profile, receipt)
        (self.project / "config").mkdir()
        (self.project / "config/engine-settings.json").write_text("{}", encoding="utf8")
        with self.assertRaisesRegex(ValueError, "Unexpected authored"):
            preview.preview_configuration(self.project, self.profile, self.receipt)

    def test_preview_inputs_must_be_private_and_unmodified(self):
        src = self.project / preview.SCRIPT
        files = {preview.SCRIPT: preview.sha(src)}
        inventory = dict(files=1, linkedBytes=0, mediaCount=0)
        preview.check_private_inputs(self.project, inventory, files)
        with self.assertRaisesRegex(ValueError, "inventory"):
            preview.check_private_inputs(self.project, dict(inventory, linkedBytes=10), files)
        src.write_bytes(b"changed")
        with self.assertRaises(ValueError):
            preview.check_private_inputs(self.project, inventory, files)
        (self.profile / "duplicate").hardlink_to(src)
        with self.assertRaisesRegex(ValueError, "Shared"):
            preview.check_private_inputs(self.project, inventory, files)

    def test_local_version_and_copy_boundary(self):
        current = self.project.parent / "current"
        local = current / "room-quality-preview-0123456789abcdef"
        local.mkdir(parents=True)
        with patch.object(preview, "CURRENT", current):
            self.assertEqual(preview.preview_root(local), local)
            for fake in ("room-ui401", "room-quality-preview-", "room-quality-preview-0123456789abcdeg"):
                (current / fake).mkdir()
                with self.assertRaises(ValueError):
                    preview.preview_root(current / fake)
        src = self.project / preview.ENTRY
        target = local / "p" / preview.ENTRY
        preview.copy_inputs([(src, target, preview.sha(src))])
        self.assertEqual(target.read_bytes(), src.read_bytes())
        self.assertFalse(src.samefile(target))
        with self.assertRaises(FileExistsError):
            preview.copy_inputs([(src, target, preview.sha(src))])
        with self.assertRaises(ValueError):
            preview.copy_inputs([(src, local / "bad", "0" * 64)])
        self.assertFalse((local / "p" / preview.SCRIPT).exists())

    def test_resume_requires_exact_immutable_subset(self):
        target = self.project.parent / "partial"
        target.mkdir()
        files = [(self.project / key, target / key, preview.sha(self.project / key))
                 for key in (preview.ENTRY, preview.SCRIPT)]
        preview.copy_inputs(files[:1])
        self.assertEqual(preview.resume_inputs(target, files), files[1:])
        with self.assertRaises(ValueError):
            preview.resume_inputs(target, files + files)
        preview.copy_inputs(files[1:])
        self.assertEqual(preview.resume_inputs(target, files), [])
        (target / preview.SCRIPT).write_bytes(b"different")
        with self.assertRaises(ValueError):
            preview.resume_inputs(target, files)
        (target / preview.SCRIPT).write_bytes((self.project / preview.SCRIPT).read_bytes())
        (target / "save").mkdir()
        with self.assertRaisesRegex(ValueError, "Unexpected directory"):
            preview.resume_inputs(target, files)

    def test_shared_lighting_requires_complete_checked_profile(self):
        handoff = self.project / "handoff.json"
        self.assertEqual(preview.lighting_options(False, handoff), {})
        self.assertEqual(preview.lighting_options(False, handoff, per_sample=True), {})
        for malformed in (0, 1, "true", None, []):
            with self.assertRaisesRegex(ValueError, "Invalid lighting"):
                preview.lighting_options(malformed, handoff)
            with self.assertRaisesRegex(ValueError, "Invalid lighting"):
                preview.lighting_options(False, handoff, per_sample=malformed)
        base = self.project / "resources/shaders"
        entries = {}
        for mask in range(32):
            features = ("_object", "_bindless", "_clipmap", "_field")
            stem = "mesh" + "".join(s for i, s in enumerate(features) if mask & (1 << i))
            suffix = "_lighting" if mask & 16 else ""
            entries[str(base / (stem + "_early_shared" + suffix + ".frag.spv"))] = "1" * 64
        handoff.write_text(json.dumps({"files": entries}), encoding="utf8")
        self.assertEqual(preview.lighting_options(True, handoff), {"render.msaaSharedLighting": True})
        self.assertEqual(preview.lighting_options(True, handoff, per_sample=True),
                         {"render.msaaSharedLighting": False})
        key, digest = entries.popitem()
        entries[str(self.profile / Path(key).name)] = digest
        handoff.write_text(json.dumps({"files": entries}), encoding="utf8")
        with self.assertRaisesRegex(ValueError, "does not include"):
            preview.lighting_options(True, handoff)
        with self.assertRaisesRegex(ValueError, "does not include"):
            preview.lighting_options(True, handoff, per_sample=True)

    def test_sample_rate_launch_is_separate_from_geometry_limit(self):
        for limit in (1, 2, 4):
            for precise in (True, False):
                args = ["preview", "check", "--run", str(self.project), "--digest", "1" * 64,
                        "--max-msaa", str(limit)]
                if precise:
                    args.append("--per-sample-lighting")
                with self.subTest(limit=limit, precise=precise), patch("sys.argv", args), \
                        patch("builtins.print"), patch.object(preview, "preview_root", return_value=self.project), \
                        patch.object(preview, "player_arguments", return_value=([], None, {}, "test")) as make:
                    self.assertEqual(preview.main(), 0)
                    self.assertEqual(make.call_args.kwargs, dict(max_msaa=limit, per_sample=precise))

    def test_no_default_profile_or_foreign_deployment(self):
        with self.assertRaises(ValueError):
            preview.local_root(self.profile)
        with self.assertRaises(ValueError):
            preview.deployment(Path("handoff.json"), "invalid", "invalid")
        with patch.dict("os.environ", {"AZURERENDER_EDITOR_CONFIG": "outside", "PATH": "safe"}, clear=True):
            environment = preview.environment(self.project)
            self.assertNotIn("AZURERENDER_EDITOR_CONFIG", environment)
            self.assertEqual(environment["PATH"], "safe")
            self.assertEqual(environment["AZURERENDER_RESOURCE_ROOT"], str(self.project))
