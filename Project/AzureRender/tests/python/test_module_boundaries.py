"""Exercise the dependency checker on independent CMake and include fixtures."""
import engine_paths
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

CHECKER = engine_paths.TOOLS / 'cli/maintenance/check_module_boundaries.py'

class BoundaryTests(unittest.TestCase):
    def run_case(self, runtime_include='', editor_include='', dependency='', host_include=None, ui_include=None,
                 graph_dependency=None, extra_files=None, extra_targets=(), editor_dependency=None, libraries=None,
                 editor_include_dir=None):
        with tempfile.TemporaryDirectory(prefix='azure-boundary-') as temporary:
            root = Path(temporary)
            for module in ['runtime', 'editor', 'gameplay']:
                (root / 'src' / module).mkdir(parents=True)
            (root / 'src/runtime/Core.cpp').write_text(runtime_include, encoding='utf-8')
            (root / 'src/runtime/Core.hpp').write_text('#pragma once\n', encoding='utf-8')
            (root / 'src/runtime/ScriptRuntime.hpp').write_text('#pragma once\n', encoding='utf-8')
            (root / 'src/editor/Panel.cpp').write_text(editor_include, encoding='utf-8')
            (root / 'src/editor/Panel.hpp').write_text('#pragma once\n', encoding='utf-8')
            (root / 'src/gameplay/Mechanism.hpp').write_text('#pragma once\n', encoding='utf-8')
            (root / 'src/gameplay/Mechanism.cpp').write_text('#include "runtime/Core.hpp"\n', encoding='utf-8')
            reply = root / 'build/.cmake/api/v1/reply'
            reply.mkdir(parents=True)
            targets = [
                {'name':'AzureRuntime', 'id':'runtime', 'sources':[{'path':'src/runtime/Core.cpp'}], 'dependencies':[{'id':dependency}] if dependency else []},
                {'name':'AzureEditor', 'id':'editor', 'sources':[{'path':'src/editor/Panel.cpp'}], 'dependencies':[{'id':'runtime'}]},
                {'name':'AzureGameplay', 'id':'gameplay', 'sources':[{'path':'src/gameplay/Mechanism.cpp'}], 'dependencies':[{'id':'runtime'}]},
            ]
            if editor_include_dir is not None:
                targets[1]['compileGroups'] = [{'includes':[{'path':str(root/'src'/editor_include_dir)}]}]
            if editor_dependency is not None:
                targets[1]['dependencies'].append({'id': editor_dependency})
            if graph_dependency is not None:
                targets.append({'name':'AzureGraph', 'id':'graph', 'sources':[],
                                'dependencies':[{'id':graph_dependency}]})
            if ui_include is not None:
                (root/'src/ui').mkdir()
                (root/'src/ui/Widgets.cpp').write_text(ui_include,encoding='utf-8')
                targets.append({'name':'AzureUi','id':'ui','sources':[{'path':'src/ui/Widgets.cpp'}]})
            if host_include is not None:
                (root/'src/player').mkdir()
                (root/'src/player/Host.cpp').write_text(host_include,encoding='utf-8')
                targets.append({'name':'AzurePlayerHost','id':'host','sources':[{'path':'src/player/Host.cpp'}],
                                'compileGroups':[{'defines':[{'define':'AZURE_WITH_EDITOR=0'}]}]})
            for path, text in (extra_files or {}).items():
                file = root / 'src' / path
                file.parent.mkdir(parents=True, exist_ok=True)
                file.write_text(text, encoding='utf-8')
            for name, path, dependencies in extra_targets:
                targets.append(dict(name=name, id=name, sources=[dict(path='src/' + path, compileGroupIndex=0)],
                                    dependencies=[dict(id=dep) for dep in dependencies]))
            for target in targets:
                if libraries and target['name'] in libraries:
                    target['link'] = {'commandFragments':[{'role':'libraries','fragment':libraries[target['name']]}]}
                (reply / (target['id'] + '.json')).write_text(json.dumps(target), encoding='utf-8')
            model = {'paths':{'source':str(root), 'build':str(root/'build')}, 'configurations':[{'targets':[
                {'name':t['name'], 'id':t['id'], 'jsonFile':t['id']+'.json'} for t in targets]}]}
            (reply/'codemodel-v2.json').write_text(json.dumps(model), encoding='utf-8')
            return subprocess.run([sys.executable,str(CHECKER),'--source',str(root),'--build-dir',str(root/'build')],capture_output=True,text=True)

    def test_private_include_roots_and_indirect_unqualified_headers(self):
        files = {'plugins/narrative/Plugin.hpp':'#pragma once',
                 'editor/Plugin.hpp':'#pragma once'}
        root = 'plugins/narrative'
        direct = self.run_case(editor_include='#include "Plugin.hpp"', extra_files=files, editor_include_dir=root)
        self.assertEqual(direct.returncode, 0, direct.stdout)
        for path in ('<Plugin.hpp>', '"Reach.hpp"', r'<plugins\narrative\Plugin.hpp>'):
            headers = dict(files)
            if path == '"Reach.hpp"':
                headers['editor/Reach.hpp'] = '#include <Plugin.hpp>'
            result = self.run_case(editor_include='#include '+path, extra_files=headers, editor_include_dir=root)
            self.assertNotEqual(result.returncode, 0, result.stdout)
            self.assertGreater(json.loads(result.stdout)['editorIsolation']['pluginIncludes'], 0)

    def test_editor_contracts_do_not_pull_in_playback_or_renderers(self):
        for api, implementation in (
                ('editor/EditorSession.hpp', 'runtime/GameRuntime.hpp'),
                ('editor/EditorContext.hpp', 'runtime/PresentationRuntime.hpp'),
                ('editor/plugins/EditorPluginContext.hpp', 'render/RenderViewContext.hpp'),
                ('extensions/EditorExtensions.hpp', 'extensions/ISceneRenderer.hpp'),
                ('extensions/ExtensionFactories.hpp', 'extensions/ExtensionRegistry.hpp')):
            with self.subTest(api=api):
                files = {api:'#include "editor/Forward.hpp"',
                         'editor/Forward.hpp':f'#include "{implementation}"', implementation:'#pragma once'}
                result = self.run_case(extra_files=files)
                self.assertNotEqual(result.returncode, 0, result.stdout)
                report = json.loads(result.stdout)
                self.assertEqual(report['editorApi'], {'headers':1, 'implementationIncludes':1})
                self.assertTrue(any(v['kind']=='editor-api' for v in report['violations']))
        result = self.run_case(editor_include='#include "runtime/GameRuntime.hpp"',
                               extra_files={'runtime/GameRuntime.hpp':'#pragma once'})
        self.assertEqual(result.returncode, 0, result.stdout)

    def test_contracts_reject_transitive_host_and_service_dependencies(self):
        pairs = (
            ('runtime/camera/CameraRegistry.hpp', 'render/RenderSettings.hpp'),
            ('runtime/camera/GameCameraService.hpp', 'runtime/GameRuntime.hpp'),
            ('render/RenderCamera.hpp', 'render/RenderContext.hpp'),
            ('render/RenderViewContext.hpp', 'render/RenderSettings.hpp'),
            ('render/RenderFrameContext.hpp', 'render/RenderContext.hpp'),
            ('runtime/IRuntimeService.hpp', 'runtime/SessionCalendar.hpp'),
            ('runtime/RuntimeServiceRegistry.hpp', 'runtime/PhysicsWorld.hpp'),
        )
        for entry, implementation in pairs:
            with self.subTest(entry=entry):
                helper = entry.split('/')[0] + '/Helper.hpp'
                files = {entry: f'#include "{helper}"', helper: f'#include "{implementation}"',
                         implementation: '#pragma once'}
                result = self.run_case(extra_files=files)
                self.assertNotEqual(result.returncode, 0, result.stdout)
                problems = json.loads(result.stdout)['violations']
                self.assertTrue(any(item['kind'] == 'contract-include' and item['include'] == implementation
                                    for item in problems), problems)

        # A host implementation can consume both contracts and concrete settings.
        result = self.run_case(runtime_include='#include "runtime/camera/CameraRegistry.hpp"\n'
                                               '#include "render/RenderSettings.hpp"',
                               extra_files={'runtime/camera/CameraRegistry.hpp': '#pragma once',
                                            'render/RenderSettings.hpp': '#pragma once'})
        self.assertEqual(result.returncode, 0, result.stdout)

    def test_compiler_evidence_needs_complete_active_objects(self):
        from cli.maintenance.editor_compiler_dependencies import compiled_headers
        active = 'CMakeFiles/AzureEditor.dir/src/Panel.cpp.obj'
        old = 'CMakeFiles/AzureEditor.dir/src/Moved.cpp.obj'
        targets = [active.replace('/', chr(92)) + ': CXX_COMPILER', 'other.o: CXX_COMPILER']
        counts = {'AzureEditor':1}
        deps = [old+': #deps 1, deps mtime 2 (STALE)', '    unrelated', '',
                active+': #deps 1, deps mtime 3 (VALID)', '    ../src/plugins/narrative/Hidden.hpp']
        self.assertEqual(compiled_headers(targets, deps, counts),
                         {'AzureEditor':{'../src/plugins/narrative/Hidden.hpp'}})
        for bad in ([], deps[:-1], [deps[-2].replace('VALID','STALE'), deps[-1]], deps+['    extra']):
            with self.assertRaises(ValueError):
                compiled_headers(targets, bad, counts)
        with self.assertRaises(ValueError):
            compiled_headers(targets, deps, {'AzureEditor':2})

    def test_compiled_header_attribution(self):
        from unittest.mock import patch
        from cli.maintenance.editor_compiler_dependencies import compiler_audit
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder).resolve()
            path = root / 'src/plugins/narrative/document/Codec.hpp'
            path.parent.mkdir(parents=True)
            path.write_text('#pragma once', encoding='utf-8')
            build = root / 'build'
            build.mkdir()
            counts = {'AzureEditor': 1, 'AzureNarrativeDocuments': 1}
            names = ['CMakeFiles/' + target + '.dir/Main.cpp.obj' for target in counts]
            listing = ''.join(name + ': CXX_COMPILER\n' for name in names)
            deps = ''.join(name + ': #deps 1, deps mtime 3 (VALID)\n    ../src/plugins/narrative/document/Codec.hpp\n'
                           for name in names)
            def run(ninja, *, cwd, **kwargs):
                data = listing if ninja[2] == 'targets' else deps
                return subprocess.CompletedProcess(ninja, 0, data.encode())
            with patch('cli.maintenance.editor_compiler_dependencies.subprocess.run', side_effect=run):
                report, violations = compiler_audit('ninja', root, build, counts,
                    lambda target, header: target == 'AzureEditor' and header == path)
            self.assertEqual(report['AzureNarrativeDocuments']['localFiles'], 1)
            self.assertEqual([row['from'] for row in violations], ['AzureEditor'])

    def test_unlisted_plugin_cannot_hide_in_a_bare_application(self):
        files = {'main.cpp': '', 'plugins/custom/Tool.cpp': '', 'plugins/custom/Tool.hpp': '#pragma once'}
        tool = ('CustomTool', 'plugins/custom/Tool.cpp', [])
        host = ('AzureEditorBare', 'main.cpp', ['editor'])
        ok = self.run_case(extra_files=files, extra_targets=[host, tool])
        self.assertEqual(ok.returncode, 0, ok.stdout)
        linked = self.run_case(extra_files=files, extra_targets=[
            ('AzureEditorBare', 'main.cpp', ['editor', 'CustomTool']), tool])
        self.assertNotEqual(linked.returncode, 0, linked.stdout)
        self.assertGreater(json.loads(linked.stdout)['editorIsolation']['pluginLinks'], 0)
        files['main.cpp'] = '#include "plugins/custom/Tool.hpp"'
        included = self.run_case(extra_files=files, extra_targets=[host, tool])
        self.assertNotEqual(included.returncode, 0, included.stdout)
        self.assertGreater(json.loads(included.stdout)['editorIsolation']['pluginIncludes'], 0)

    def test_editor_rejects_plugin_libraries_without_a_target_edge(self):
        for name in ('"D:\\SDK\\AzureNarrativeEditor.lib"', '-lAzureNarrative', 'bin/libAzureNarrativeStages.a'):
            with self.subTest(name=name):
                result=self.run_case(libraries={'AzureEditor':name})
                self.assertNotEqual(result.returncode, 0, result.stdout)
                self.assertIn('plugin-library', result.stdout)
        good=self.run_case(libraries={'AzureEditor':'libAzureNarrativeExamples.a'})
        self.assertEqual(good.returncode, 0, good.stdout)

    def test_document_rejects_game_runtime_dependency(self):
        name = 'plugins/narrative/document/Reader.cpp'
        result = self.run_case(extra_files={name: 'int read();'},
                               extra_targets=[('AzureNarrativeDocuments', name, ['runtime'])])
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn('AzureNarrativeDocuments', result.stdout)
        self.assertIn('AzureRuntime', result.stdout)

    def test_document_has_no_concrete_stage_dependencies(self):
        base='plugins/narrative/document/'
        for name,header in [('StoryDocument','assets/Layered2DState.hpp'),
                            ('StorySampling','plugins/narrative/stages/Scene3DStageAdapter.hpp'),
                            ('StoryTimeline','plugins/narrative/stages/LayeredTimeline.hpp'),
                            ('Caption','runtime/UiCaption.hpp'),
                            ('Dataset','runtime/LuaDataset.hpp'),
                            ('Nested/Utility','editor/Panel.hpp')]:
            with self.subTest(unit=name):
                source=base+name+'.cpp'
                files={source:f'#include "{base}StoryRules.hpp"',base+'StoryRules.hpp':f'#include "{header}"',
                       header:'#pragma once'}
                result=self.run_case(extra_files=files,extra_targets=[('AzureNarrativeDocuments',source,[])])
                self.assertNotEqual(result.returncode,0,result.stdout)
                report=json.loads(result.stdout)
                self.assertGreater(report['narrativeIsolation']['documentStageIncludes'],0)
                self.assertTrue(any(v['kind']=='document-stage' for v in report['violations']))

    def test_narrative_is_render_free_and_independent(self):
        source = 'narrative/Graph.cpp'
        targets = [('AzureNarrative', source, [])]
        for header in ('editor/Panel.hpp', 'runtime/Core.hpp', 'assets/Layered2DState.hpp'):
            files = {source: f'#include "{header}"', 'assets/Layered2DState.hpp': '#pragma once'}
            result = self.run_case(extra_files=files, extra_targets=targets)
            self.assertNotEqual(result.returncode, 0, result.stdout)
            self.assertIn('AzureNarrative', result.stdout)
        result = self.run_case(extra_files={source: '#include <map>'}, extra_targets=targets)
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)

    def test_private_helpers_cannot_attach_narrative_to_the_host(self):
        files = {'narrative/Node.cpp': '#include <map>', 'narrative/Node.hpp': '#pragma once'}
        targets = [('AzureNarrative', 'narrative/Node.cpp', []), ('Bridge', 'Bridge.cpp', ['AzureNarrative'])]
        result = self.run_case(editor_dependency='Bridge', extra_files=files, extra_targets=targets)
        self.assertGreater(json.loads(result.stdout)['editorIsolation']['pluginLinks'], 0)
        result = self.run_case(editor_include='#include <narrative/Node.hpp>', extra_files=files, extra_targets=targets)
        self.assertGreater(json.loads(result.stdout)['editorIsolation']['pluginIncludes'], 0)

    def test_editor_plugin_isolation(self):
        files = {'plugins/narrative/Plugin.hpp': '#pragma once',
                 'plugins/narrative/Plugin.cpp': '#include "editor/Panel.hpp"',
                 'editor/Indirect.hpp': '#include <plugins/narrative/Plugin.hpp>'}
        plugin = ('AzureNarrativeEditor', 'plugins/narrative/Plugin.cpp', ['editor'])
        for dependency, extra in [('AzureNarrativeEditor', []), ('Glue', [('Glue', 'Glue.cpp', ['AzureNarrativeEditor'])])]:
            result = self.run_case(editor_dependency=dependency, extra_files=files, extra_targets=[plugin, *extra])
            self.assertNotEqual(result.returncode, 0, result.stdout)
            self.assertGreater(json.loads(result.stdout)['editorIsolation']['pluginLinks'], 0)
        for header in ('plugins/narrative/Plugin.hpp', 'editor/Indirect.hpp'):
            result = self.run_case(editor_include=f'#include "{header}"', extra_files=files, extra_targets=[plugin])
            self.assertNotEqual(result.returncode, 0, result.stdout)
            self.assertGreater(json.loads(result.stdout)['editorIsolation']['pluginIncludes'], 0)
        del files['editor/Indirect.hpp']
        wrong_owner = ('AzureEditor', 'plugins/narrative/Plugin.cpp', [])
        result = self.run_case(extra_files=files, extra_targets=[wrong_owner])
        self.assertIn('source-ownership', result.stdout)
        result = self.run_case(extra_files=files, extra_targets=[plugin])
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)

    def test_ui_cannot_include_editor(self):
        result=self.run_case(ui_include='#include "editor/Panel.hpp"\n')
        self.assertNotEqual(result.returncode,0,result.stdout)
        self.assertIn('AzureUi',result.stdout)

    def test_allowed_editor_dependency(self):
        result = self.run_case(editor_include='#include "runtime/Core.hpp"\n')
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)

    def test_layer_cache_is_an_asset_contract_not_a_runtime_dependency(self):
        for header, allowed in [('LayerPathCache', True), ('PosePostProcessStack', False)]:
            with self.subTest(header=header):
                result = self.run_case(extra_files={
                    f'animation/{header}.hpp': '#include "animation/MaskedAnimation.hpp"',
                    'animation/MaskedAnimation.hpp': '',
                    'animation/AnimationBlend.cpp': f'#include "animation/{header}.hpp"',
                    'animation/PresentedPose.hpp': f'#include "animation/{header}.hpp"',
                    'scenes/CharacterInstances.cpp': '#include "animation/PresentedPose.hpp"',
                }, extra_targets=[
                    ('AzureAssets', 'animation/AnimationBlend.cpp', []),
                    ('AzureSceneRenderers', 'scenes/CharacterInstances.cpp', []),
                ])
                self.assertEqual(result.returncode == 0, allowed, result.stderr + result.stdout)
                if not allowed:
                    self.assertIn('AzureRuntime', result.stdout)

    def test_runtime_cannot_include_editor(self):
        result = self.run_case(runtime_include='#include "editor/Panel.hpp"\n')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('AzureRuntime', result.stdout)
        self.assertIn('AzureEditor', result.stdout)

    def test_runtime_cannot_include_lua_backend(self):
        result=self.run_case(runtime_include='#include "runtime/ScriptRuntime.hpp"\n')
        self.assertNotEqual(result.returncode,0,result.stdout)
        self.assertIn('AzureLuaScripting',result.stdout)

    def test_reverse_target_edge_rejected(self):
        result = self.run_case(dependency='editor')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('dependency', result.stdout)

    def test_runtime_cannot_include_shared_mechanism(self):
        result = self.run_case(runtime_include='#include "gameplay/Mechanism.hpp"\n')
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn('AzureGameplay', result.stdout)

    def test_runtime_cannot_link_shared_mechanism(self):
        result = self.run_case(dependency='gameplay')
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn('dependency', result.stdout)

    def test_include_cycles_do_not_hide_violation(self):
        result = self.run_case(runtime_include='#include "Core.hpp"\n#include "editor/Panel.hpp"\n',
                               editor_include='#include "runtime/Core.hpp"\n')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('include', result.stdout)

    def test_player_uses_effective_compile_definitions(self):
        result = self.run_case(host_include='#if AZURE_WITH_EDITOR\n#include "editor/Panel.hpp"\n#endif\n')
        self.assertEqual(result.returncode, 0, result.stdout)

    def test_player_unconditional_editor_include_rejected(self):
        result = self.run_case(host_include='#include "editor/Panel.hpp"\n')
        self.assertNotEqual(result.returncode,0)
        self.assertIn('AzurePlayerHost',result.stdout)

    def test_graph_uses_rhi_contracts_without_a_concrete_backend(self):
        contracts = ('Rhi', 'LocalReadDependency')
        backends = ('VulkanRhi', 'NullRhi', 'VulkanLocalReadPass')
        headers = {f'rhi/{name}.hpp': '' for name in contracts + backends}
        for name in contracts + backends:
            with self.subTest(header=name):
                result = self.run_case(extra_files={
                    **headers, 'render/graph/Plan.cpp': f'#include "rhi/{name}.hpp"',
                }, extra_targets=[('AzureGraph', 'render/graph/Plan.cpp', [])])
                self.assertEqual(result.returncode == 0, name in contracts, result.stdout)
        result = self.run_case(extra_files={
            **headers, 'render/graph/Plan.cpp': '#include "rhi/LocalReadDependency.hpp"',
            'rhi/LocalReadDependency.hpp': '#include "rhi/VulkanLocalReadPass.hpp"',
        }, extra_targets=[('AzureGraph', 'render/graph/Plan.cpp', [])])
        self.assertNotEqual(result.returncode, 0, result.stdout)
        result = self.run_case(extra_targets=[
            ('AzureGraph', 'render/graph/Plan.cpp', ['AzureRhi']),
            ('AzureRhi', 'rhi/NullRhi.cpp', []),
        ])
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('AzureRhi', result.stdout)

    def test_shader_reload_uses_a_process_without_rendering_or_geometry(self):
        for header in ('platform/ProcessRunner.hpp', 'render/RenderGraph.hpp', 'platform/GlfwFrontend.hpp',
                       'assets/generators/ProceduralContracts.hpp', 'devtools/GeometryProcessCompiler.hpp'):
            with self.subTest(header=header):
                result = self.run_case(extra_files={
                    header: '', 'devtools/ShaderCompileJob.cpp': f'#include "{header}"',
                }, extra_targets=[('AzureDevtools', 'devtools/ShaderCompileJob.cpp', [])])
                self.assertEqual(result.returncode == 0, header == 'platform/ProcessRunner.hpp', result.stdout)

    def test_protocol_uses_process_lifetime_without_a_window_dependency(self):
        for header, allowed in [('WindowsProcess', True), ('GlfwFrontend', False)]:
            with self.subTest(header=header):
                result = self.run_case(extra_files={
                    f'platform/{header}.hpp': '',
                    'ai/ModelProcess.cpp': f'#include "platform/{header}.hpp"',
                }, extra_targets=[('AzureAI', 'ai/ModelProcess.cpp', [])])
                self.assertEqual(result.returncode == 0, allowed, result.stdout)

    def test_process_runner_has_no_render_or_protocol_dependency(self):
        for include in ('ai/ModelClient.hpp', 'platform/GlfwFrontend.hpp', 'render/RenderGraph.hpp'):
            with self.subTest(include=include):
                result = self.run_case(extra_files={
                    include: '', 'platform/ProcessRunner.cpp': f'#include "{include}"',
                }, extra_targets=[('AzureNativeProcess', 'platform/ProcessRunner.cpp', [])])
                self.assertNotEqual(result.returncode, 0)
                self.assertIn('AzureNativeProcess', result.stdout)

    def test_graph_object_cannot_link_the_editor(self):
        result = self.run_case(graph_dependency='editor')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('AzureGraph', result.stdout)

    def test_render_core_cannot_reach_a_renderer_through_a_header(self):
        result = self.run_case(extra_files={
            'render/Pass.cpp': '#include "render/Options.hpp"',
            'render/Options.hpp': '#include "scenes/SampleSceneRenderer.hpp"',
            'scenes/SampleSceneRenderer.hpp': '#pragma once',
        }, extra_targets=[('AzureRenderCore', 'render/Pass.cpp', [])])
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('AzureSceneRenderers', result.stdout)
        self.assertIn('Pass.cpp', result.stdout)

    def test_asset_tool_cannot_link_render_core(self):
        result = self.run_case(extra_targets=[
            ('AzureAssetExchange', 'tool/Main.cpp', ['AzureRenderCore']),
            ('AzureRenderCore', 'render/Pass.cpp', []),
        ])
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('AzureAssetExchange', result.stdout)

    def test_codec_cannot_include_the_asset_converter(self):
        result = self.run_case(extra_files={
            'assets/image/ImageCodec.cpp': '#include "assets/AssetTransfer.hpp"',
            'assets/AssetTransfer.hpp': '#pragma once',
        }, extra_targets=[('AzureImageCodec', 'assets/image/ImageCodec.cpp', [])])
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('AzureAssetFormats', result.stdout)

    def test_render_core_cannot_absorb_audio_sources(self):
        result = self.run_case(extra_files={'assets/audio/AudioCodec.cpp': ''},
                               extra_targets=[('AzureRenderCore', 'assets/audio/AudioCodec.cpp', [])])
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('source-ownership', result.stdout)

    def test_tests_link_the_recording_backend_instead_of_recompiling_it(self):
        result = self.run_case(extra_files={'rhi/NullRhi.cpp': ''}, extra_targets=[
            ('AzureRhi', 'rhi/NullRhi.cpp', []),
            ('AzureViewTests', 'rhi/NullRhi.cpp', ['AzureRhi']),
        ])
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('duplicate-compilation', result.stdout)
        self.assertIn('AzureViewTests', result.stdout)

    def test_assets_can_use_sampler_values_but_not_device_commands(self):
        sources = [('AzureAssets', 'assets/Material.cpp', [])]
        headers = {'rhi/SamplerDesc.hpp': '', 'rhi/Rhi.hpp': ''}
        for header, allowed in [('SamplerDesc', True), ('Rhi', False)]:
            with self.subTest(header=header):
                headers['assets/Material.cpp'] = f'#include "rhi/{header}.hpp"'
                result = self.run_case(extra_files=headers, extra_targets=sources)
                self.assertEqual(result.returncode == 0, allowed, result.stdout)

    def test_application_assembly_cannot_include_private_project_headers(self):
        header = '#include "exploration/ExplorationModule.hpp"'
        files = {'../examples/exploration/ExplorationModule.hpp': '#pragma once'}
        for name, allowed in [('AzureRuntime', False), ('AzureRenderCore', False),
                              ('AzureEditor', False), ('AzureProjectRuntime', False)]:
            with self.subTest(name=name):
                # The fixture already declares AzureRuntime and AzureEditor.
                if name == 'AzureRuntime':
                    result = self.run_case(runtime_include=header, extra_files=files)
                elif name == 'AzureEditor':
                    result = self.run_case(editor_include=header, extra_files=files)
                else:
                    path = 'render/Pass.cpp' if name == 'AzureRenderCore' else 'app/ProjectRuntimeAssembly.cpp'
                    result = self.run_case(extra_files={**files, path:header}, extra_targets=[(name, path, [])])
                self.assertEqual(result.returncode == 0, allowed, result.stdout + result.stderr)
                if not allowed:
                    self.assertIn('AzureExploration', result.stdout)

    def test_nested_project_headers_are_private_to_the_example(self):
        result = self.run_case(editor_include='#include "exploration/detail/Rules.hpp"',
                               extra_files={'../examples/exploration/detail/Rules.hpp': '#pragma once'})
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn('AzureExploration', result.stdout)

    def test_application_cannot_link_two_project_modules(self):
        result = self.run_case(extra_targets=[
            ('AzureExploration', '../examples/exploration/Policy.cpp', ['gameplay']),
            ('AzureRenderOnly', '../examples/render-only/Module.cpp', ['gameplay']),
            ('AzureProjectRuntime', 'app/ProjectRuntimeAssembly.cpp', ['AzureExploration', 'AzureRenderOnly']),
        ])
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn('multiple-project-modules', result.stdout)

    def test_render_only_module_stays_on_the_application_side(self):
        path = '../examples/render-only/Module.cpp'
        for name in ('AzureRenderOnly', 'AzureRenderCore'):
            with self.subTest(target=name):
                result = self.run_case(extra_files={path: '#include "gameplay/ProjectModule.hpp"',
                                                    'gameplay/ProjectModule.hpp': '#pragma once'},
                                       extra_targets=[(name, path, [])])
                self.assertEqual(result.returncode == 0, name == 'AzureRenderOnly', result.stdout)
                if name == 'AzureRenderCore':
                    self.assertIn('source-ownership', result.stdout)

    def test_compiling_example_in_core_does_not_bypass_include_checks(self):
        path = '../examples/exploration/System.cpp'
        result = self.run_case(extra_files={path: 'void install() {}'},
                               extra_targets=[('AzureRenderCore', path, [])])
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn('source-ownership', result.stdout)

    def test_scene_renderer_uses_core_and_asset_data(self):
        result = self.run_case(extra_files={
            'scenes/Renderer.cpp': '#include "render/Pass.hpp"',
            'render/Pass.hpp': '#include "assets/MaterialData.hpp"',
            'assets/MaterialData.hpp': '#pragma once',
        }, extra_targets=[
            ('AzureSceneRenderers', 'scenes/Renderer.cpp', ['AzureRenderCore']),
            ('AzureRenderCore', 'render/Pass.cpp', ['AzureAssets']),
            ('AzureAssets', 'assets/MaterialData.cpp', []),
        ])
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)

if __name__ == '__main__':
    unittest.main()
