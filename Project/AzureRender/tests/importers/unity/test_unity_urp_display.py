"""Renderer order, camera selection and independent scene-linear grade controls."""
from pathlib import Path
from types import SimpleNamespace
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
from test_unity_light_sources import block, ref
from compile import Compiler
from unity_light_sources import SceneLights
from unity_source import Project
from unity_urp_display import camera_output, bind_scene_grade


class UrpDisplayTests(unittest.TestCase):
    def source(self, event=500, enabled=1, renderer=-1, cameras=1):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        root = Path(scratch.name)
        (root / "Assets").mkdir()
        (root / "ProjectSettings").mkdir()
        (root / "ProjectSettings/GraphicsSettings.asset").write_text(
            block(1, "GraphicsSettings", m_CustomRenderPipeline={"guid": "b" * 32, "fileID": 10}))
        pipeline = root / "Assets/Pipeline.asset"
        pipeline.with_suffix(".asset.meta").write_text("guid: " + "b" * 32)
        assembly = "Unity.RenderPipelines.Universal.Runtime::"
        pipeline.write_text(
            block(10, "MonoBehaviour", m_RendererDataList=[ref(11), ref(12)], m_DefaultRendererIndex=1) +
            block(11, "MonoBehaviour", m_RendererFeatures=[]) +
            block(12, "MonoBehaviour", m_RendererFeatures=[ref(18)]) +
            block(18, "MonoBehaviour", m_EditorClassIdentifier=assembly + "Beautify.Universal.BeautifyRendererFeature",
                  renderPassEvent=event, m_Active=enabled))
        scene = root / "Assets/Scene.unity"
        scene.write_text("".join(
            block(i, "GameObject", m_Name="Camera", m_IsActive=1, m_TagString="MainCamera") +
            block(i + 100, "Transform", m_GameObject=ref(i), m_Father=ref(0)) +
            block(i + 200, "Camera", m_GameObject=ref(i)) +
            block(i + 300, "MonoBehaviour", m_GameObject=ref(i), m_Antialiasing=1,
                  m_RendererIndex=renderer, m_RenderPostProcessing=1,
                  m_EditorClassIdentifier=assembly + "UnityEngine.Rendering.Universal.UniversalAdditionalCameraData")
            for i in range(1, cameras + 1)))
        return camera_output(SceneLights(Compiler(Project(root), scene, root), []), "all")

    def test_active_camera_resolves_pipeline_default_and_explicit_override(self):
        camera = self.source()
        self.assertEqual(camera["antiAliasing"], 1)
        self.assertEqual(camera["beautifyEvent"], 500)
        self.assertNotIn("beautifyEvent", self.source(renderer=0))
        self.assertNotIn("beautifyEvent", self.source(enabled=0))
        self.assertEqual(self.source(cameras=2), {})

    def test_early_grade_preserves_controls_in_their_original_domains(self):
        grade = {"contrast": 1.08, "tint": [1.1, .98, .92], "gradeLift": [-.04, .01, .06],
                 "gradeGamma": [1.1, .93, 1.2]}
        source = dict(grade)
        self.assertTrue(bind_scene_grade(grade, self.source(), [1., .7, .8]))
        self.assertEqual(grade, dict(source, sceneLinearGrade=True, sceneTint=[1., .7, .8]))
        self.assertTrue(bind_scene_grade(grade, self.source(), [1., .7, .8]))
        self.assertEqual(grade, dict(source, sceneLinearGrade=True, sceneTint=[1., .7, .8]))

    def test_scenario_grade_only_accepts_a_boolean_and_finite_linear_multipliers(self):
        from unity_scenarios import scenario_lighting
        data = {"sceneLinearGrade": True, "sceneTint": [1., 0., 4.]}
        owner = SimpleNamespace(runtime_config={"lightingScenarios": {"dusk": {"renderSettings": data}}})
        self.assertEqual(scenario_lighting(owner, "dusk")["renderSettings"], data)
        for name, invalid in (("sceneLinearGrade", 1), ("sceneTint", [.2, .4]),
                              ("sceneTint", [0., 1., 4.1]), ("sceneTint", [0., 1., float("nan")])):
            original = data[name]
            data[name] = invalid
            with self.assertRaisesRegex(ValueError, name):
                scenario_lighting(owner, "dusk")
            data[name] = original

    def test_keep_late_unknown_and_nonlinear_stacks(self):
        for camera, extra in (({}, {}), (self.source(600), {}), (self.source(), {"toneMapping": True})):
            grade = {"contrast": 1.1, "gradeGamma": [1., .9, 1.1], **extra}
            copy = dict(grade)
            self.assertFalse(bind_scene_grade(grade, camera, [1., .8, .1]))
            self.assertEqual(copy, grade)
