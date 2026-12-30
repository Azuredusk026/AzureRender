"""Check first-party CMake target dependencies and transitive local includes."""
import argparse
import json
from functools import lru_cache
from pathlib import Path
import re

if not __package__:
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    __package__ = "cli.maintenance"

PROJECT_MODULES = {"exploration": "AzureExploration", "render-only": "AzureRenderOnly"}

# Direct module relationships. The File API also reports transitive static
# libraries, and public headers expose their value types to downstream users.
MODULES = {
    'AzureFoundation': (),
    'AzureUi': (),
    'AzureNativeArguments': (),
    'AzureNativeProcess': (),
    'AzurePlatform': ('AzureFoundation', 'AzureNativeArguments'),
    'AzureRhiContracts': (),
    'AzureRhi': ('AzureRhiContracts',),
    'AzureGraph': ('AzureRhiContracts',),
    'AzureSceneSettings': (),
    'AzureImageCodec': ('AzureFoundation',),
    'AzureAudioCodec': ('AzureFoundation',),
    'AzureAssets': ('AzureImageCodec',),
    'AzureAssetFormats': ('AzureAssets', 'AzureAudioCodec'),
    'AzureAssetExchange': ('AzureAssetFormats', 'AzureNativeArguments'),
    'AzureMaterialValidator': ('AzureAssets',),
    'AzureProcedural': ('AzureAssets',),
    'AzureGeometryCompiler': ('AzureProcedural',),
    'AzureOzzBake': ('AzureAssets',),
    'AzureRenderCore': ('AzureGraph', 'AzureRhi', 'AzureAssets', 'AzureSceneSettings'),
    'AzureSceneRenderers': ('AzureRenderCore',),
    'AzureReflection': ('AzureFoundation',),
    'AzureRuntime': ('AzureReflection', 'AzureRenderCore', 'AzureAssetFormats'),
    'AzureGameplay': ('AzureRuntime',),
    'AzureValidation': ('AzureRuntime',),
    'AzureScriptingHost': ('AzureRuntime',),
    'AzureLuaScripting': ('AzureScriptingHost',),
    'AzureManagedScripting': ('AzureScriptingHost',),
    **{module: ('AzureGameplay',) for module in PROJECT_MODULES.values()},
    'AzureProjectRuntime': (*PROJECT_MODULES.values(), 'AzureGameplay', 'AzureLuaScripting', 'AzureManagedScripting'),
    'AzureDevtools': ('AzureNativeProcess',),
    'AzureGeometryProcess': ('AzureNativeProcess', 'AzureProcedural'),
    'AzureAI': ('AzureFoundation', 'AzureNativeProcess'),
    'AzureEditor': ('AzureUi', 'AzurePlatform', 'AzureProjectRuntime', 'AzureAI', 'AzureNativeProcess'),
    'AzureGameplayContracts': (),
    'AzureNarrative': ('AzureGameplayContracts',),
    'AzureNarrativeDocuments': ('AzureNarrative',),
    'AzureNarrativeStages': ('AzureNarrativeDocuments', 'AzureRuntime'),
    'AzureNarrativeRuntime': ('AzureNarrativeStages',),
    'AzureNarrativeEditor': ('AzureEditor', 'AzureNarrativeStages'),
    'AzureHostOptions': ('AzureRuntime',),
    'AzureHostView': ('AzureRenderCore',),
    'AzureHostValidation': ('AzureValidation',),
    'AzureRenderEngine': ('AzurePlatform', 'AzureProjectRuntime', 'AzureSceneRenderers',
                          'AzureHostView', 'AzureHostValidation', 'AzureHostOptions'),
    'AzurePlayerHost': ('AzureRenderEngine',),
    'AzureRenderHost': ('AzureRenderEngine', 'AzureEditor', 'AzureDevtools', 'AzureGeometryProcess'),
    'AzureEditorBare': ('AzureRenderHost', 'AzureGeometryCompiler'),
}

# Object files are compiled separately but shipped in the owning static library.
OBJECT_OWNERS = {
    'AzureRenderFeatures': 'AzureRenderCore',
    'AzureStbImageWriter': 'AzureImageCodec',
}
CHECKED_TARGETS = MODULES.keys() | OBJECT_OWNERS.keys()


@lru_cache(maxsize=None)
def allowed_modules(module):
    result = {module}
    for dependency in MODULES[module]:
        result.update(allowed_modules(dependency))
    return frozenset(result)


def allowed_edge(source, destination):
    return OBJECT_OWNERS.get(destination, destination) in allowed_modules(OBJECT_OWNERS.get(source, source))


def allowed_include(source, destination):
    # Project implementations link at the root. Hosts use the shared declaration.
    if destination in PROJECT_MODULES.values():
        return source == destination
    return allowed_edge(source, destination)


def effective_includes(text, definitions):
    """Honor known build guards; conservatively inspect both unknown branches."""
    branches = []
    for line in text.splitlines():
        directive = re.match(r'^\s*#\s*(if|ifdef|ifndef|elif|else|endif)\b(.*)',line)
        if directive:
            kind, expression = directive[1], directive[2].strip()
            if kind == 'endif':
                if branches:
                    branches.pop()
            elif kind == 'else':
                if branches and branches[-1] is not None:
                    branches[-1] = not branches[-1]
            else:
                result = None
                match = re.fullmatch(r'(!)?\s*([A-Za-z_]\w*)',expression)
                if match and match[2] in definitions:
                    value = definitions[match[2]]
                    if kind in {'ifdef','ifndef'}:
                        result = kind == 'ifdef'
                    elif value in {'0','1'}:
                        result = (value != '0') != bool(match[1])
                if kind == 'elif':
                    if branches:
                        branches[-1] = None  # Inspect alternative expressions conservatively.
                else:
                    branches.append(result)
            continue
        match = re.match(r'^\s*#\s*include\s*"([^"\n]+)"',line)
        quoted = match is not None
        if not quoted:
            match = re.match(r'^\s*#\s*include\s*<([^>\n]+)>', line)
        if match and False not in branches:
            yield match[1], quoted

def owner(path):
    parts = path.parts
    if 'examples' in parts:
        example = parts[parts.index('examples') + 1:]
        if example and example[0] in PROJECT_MODULES:
            return PROJECT_MODULES[example[0]]
    if 'src' not in parts:
        return None
    tail = parts[parts.index('src') + 1:]
    if not tail:
        return None
    area = tail[0]
    if area == 'narrative':
        return 'AzureNarrative'
    if tail[:3] == ('plugins', 'narrative', 'runtime'):
        return 'AzureNarrativeRuntime'
    if tail[:3] == ('plugins', 'narrative', 'document'):
        return 'AzureNarrativeDocuments'
    if tail[:3] == ('plugins', 'narrative', 'stages'):
        return 'AzureNarrativeStages'
    if tail[:2] == ('plugins', 'narrative'):
        return 'AzureNarrativeEditor'
    if area == 'rhi':
        if len(tail) == 2 and path.name in {
                'Rhi.hpp', 'QueueOwnership.hpp', 'IGpuAllocator.hpp', 'LocalReadDependency.hpp'}:
            return 'AzureRhiContracts'
        return None if path.name == 'SamplerDesc.hpp' else 'AzureRhi'
    if area == 'render' and (path.stem in {'RenderGraph', 'TransientResourcePool'} or tail[1:2] == ('graph',)):
        return 'AzureGraph'
    if area == 'scene' and path.stem in {'TransformMath', 'TransformParity', 'TransformEditing'}:
        return 'AzureFoundation'
    if area == 'scenes':
        return 'AzureSceneSettings' if path.stem == 'BlackholeSettings' else 'AzureSceneRenderers'
    if area == 'platform' and path.stem == 'NativeArguments':
        return 'AzureNativeArguments'
    if area == 'platform' and path.stem in {'ProcessRunner', 'WindowsProcess'}:
        return 'AzureNativeProcess'
    if area=='runtime' and path.name=='ScriptRuntime.hpp':
        return 'AzureLuaScripting'
    if area=='scripting':
        if len(tail)>1 and tail[1]=='lua':return 'AzureLuaScripting'
        if len(tail)>1 and tail[1]=='dotnet':return 'AzureManagedScripting'
        return 'AzureScriptingHost'
    if area == 'animation':
        if path.stem in {'AnimationBlend', 'AnimationClipSample', 'AnimationCurve', 'ExpressionPose',
                         'LayerPathCache', 'MaskedAnimation', 'QuaternionMath'}:
            return 'AzureAssets'
        return 'AzureRenderCore' if path.stem == 'PresentedPose' else 'AzureRuntime'
    if area == 'assets':
        if tail[1] == 'generators':
            return 'AzureProcedural'
        if tail[1] == 'scene':
            return 'AzureRuntime'
        if path.stem == 'SurfaceCoverage':
            return 'AzureEditor'
        if path.stem == 'AssetTypes':
            return 'AzureFoundation'
        if tail[1] == 'model' or path.stem in {
                'AssetFormatRegistry', 'AssetTransfer', 'AssetExportJob',
                'ImageEncoder', 'ImageFormatAdapter', 'AudioEncoder', 'AudioFormatAdapter'}:
            return 'AzureAssetFormats'
        if tail[1] == 'image':
            return 'AzureImageCodec'
        if tail[1] == 'audio':
            return 'AzureAudioCodec'
        return 'AzureAssets'
    if area == 'devtools':
        return 'AzureGeometryProcess' if path.stem == 'GeometryProcessCompiler' else 'AzureDevtools'
    if area == 'ai':
        return 'AzureAI'
    if area == 'validation':
        return 'AzureValidation'
    if tail[:2] == ('gameplay', 'contracts'):
        return 'AzureGameplayContracts'
    if area == 'gameplay':
        return 'AzureGameplay'
    if area == 'app':
        if path.stem == 'ProjectRuntimeAssembly':
            return 'AzureProjectRuntime'
        if path.stem in {'ViewExecution', 'RenderGraphReport', 'HudGeometry', 'DisplayPipelines'}:
            return 'AzureHostView'
        if path.stem == 'HostValidationSession':
            return 'AzureHostValidation'
        if path.stem in {'AzureRenderOptions', 'QaIsolation', 'QaProfile', 'CommandLine', 'TechnicalSequence'}:
            return 'AzureHostOptions'
        if path.stem.startswith('Editor'):
            return 'AzureRenderHost'
        return 'AzureRenderEngine'
    if area == 'ecs' or (area == 'reflection' and path.name == 'Annotations.hpp'):
        return None  # Shared value contracts contain no runtime implementation.
    if area == 'extensions':
        if path.stem in {'SceneSettings', 'BuiltinSceneSettings'}:
            return 'AzureSceneSettings'
        if path.name in {'ExtensionDescriptor.hpp', 'IEditorPanel.hpp', 'IEditorPlugin.hpp', 'SceneType.hpp',
                          'ExtensionFactories.hpp', 'EditorExtensions.hpp'}:
            return None
        return 'AzureRenderCore'
    if area == 'diagnostics':
        return 'AzureRenderCore' if path.name.startswith('GpuCapability') else 'AzureFoundation'
    return {'foundation':'AzureFoundation', 'resources':'AzureFoundation', 'platform':'AzurePlatform', 'reflection':'AzureReflection',
            'ui':'AzureUi', 'runtime':'AzureRuntime', 'editor':'AzureEditor',
            'render':'AzureRenderCore', 'scene':'AzureRenderCore'}.get(area)

def contract_exclusions(src):
    """Interfaces that must stay usable before choosing a renderer or mounting services."""
    aggregate = {src / name for name in (
        'render/RenderContext.hpp', 'render/RenderSettings.hpp', 'runtime/GameRuntime.hpp')}
    value_headers = (
        'render/RenderCamera.hpp', 'render/CameraViewValidation.hpp', 'render/FeatureSettingsBag.hpp',
        'render/RenderDeviceContext.hpp', 'render/RenderViewContext.hpp', 'render/RenderFrameContext.hpp',
        'runtime/camera/CameraRegistry.hpp', 'runtime/camera/GameCameraService.hpp')
    result = {src / name: aggregate for name in value_headers}
    services = aggregate | {src / name for name in (
        'runtime/PhysicsWorld.hpp', 'runtime/ThirdPersonCamera.hpp',
        'runtime/InteractionRuntime.hpp', 'runtime/SessionCalendar.hpp')}
    for name in ('runtime/IRuntimeService.hpp', 'runtime/RuntimeServiceRegistry.hpp'):
        result[src / name] = services
    return result


def check(source, build, ninja=None):
    reply = build / '.cmake/api/v1/reply'
    models = sorted(reply.glob('codemodel-v2*.json'), key=lambda p:p.stat().st_mtime_ns)
    if not models:
        raise ValueError('CMake codemodel missing; configure after creating the File API query')
    model = json.loads(models[-1].read_text(encoding='utf-8'))
    violations = []
    project_dirs = [source / 'examples' / name for name in PROJECT_MODULES]
    def source_area(path):
        if any(path.is_relative_to(root) for root in project_dirs):
            return 'project'
        if path.is_relative_to(source / 'src'):
            return path.relative_to(source / 'src').parts[0]
        return None

    source_targets = {}
    compiled_sources = {}
    plugin_targets = set()
    targets = {}
    definitions = {}
    directories = {}
    for configuration in model['configurations']:
        for reference in configuration['targets']:
            data = json.loads((reply / reference['jsonFile']).read_text(encoding='utf-8'))
            targets[reference['id']] = data
            definitions[data['name']] = {record['define'].split('=',1)[0]:record['define'].split('=',1)[1] if '=' in record['define'] else '1'
                                         for group in data.get('compileGroups',[]) for record in group.get('defines',[])}
            # Account for private include roots, including unqualified names
            # such as <Panel.hpp>. Never crawl SDK or vendored headers.
            roots = directories.setdefault(data['name'], [])
            for group in data.get('compileGroups', []):
                for include in group.get('includes', []):
                    folder = (source / include['path']).resolve()
                    if folder in roots:
                        continue
                    if (folder == source or folder.is_relative_to(source / 'src') or
                            folder.is_relative_to(source / 'examples') or folder.is_relative_to(build / 'generated')):
                        roots.append(folder)
            for record in data.get('sources', []):
                path = Path(record['path'])
                if not path.is_absolute():
                    path = (build if record.get('isGenerated') else source) / path
                if path.suffix not in {'.cpp', '.hpp', '.h'}:
                    continue
                path = path.resolve()
                if data['name'] in CHECKED_TARGETS:
                    source_targets.setdefault(path, set()).add(data['name'])
                if path.suffix == '.cpp' and 'compileGroupIndex' in record:
                    area = source_area(path)
                    if area == 'plugins':
                        plugin_targets.add(data['name'])
                    # Camera, input and task unit fixtures compile individual host
                    # sources without the editor. Production targets must own them
                    # uniquely. Plugin ownership applies to test targets as well.
                    host_source = area == 'editor' and not (
                        data.get('type') == 'EXECUTABLE' and data['name'].endswith('Tests'))
                    if host_source or area in {'app', 'assets', 'render', 'runtime', 'rhi', 'scenes',
                                               'diagnostics', 'resources', 'project', 'plugins', 'narrative', 'gameplay'}:
                        compiled_sources.setdefault(path, set()).add(data['name'])
    # A source moved into a lower layer can hide the offending edge entirely.
    # Compare declared ownership with the actual translation unit as well.
    for path, users in source_targets.items():
        if path.suffix != '.cpp':
            continue
        if source_area(path) not in {'animation', 'assets', 'scenes', 'render', 'rhi', 'project', 'plugins', 'narrative', 'gameplay', 'editor'}:
            continue
        expected = owner(path)
        for user in users:
            if expected and expected != OBJECT_OWNERS.get(user, user):
                violations.append({'kind': 'source-ownership', 'file': str(path.relative_to(source)),
                                   'from': user, 'to': expected})
    for path, owners in compiled_sources.items():
        if len(owners) > 1:
            violations.append({'kind':'duplicate-compilation','file':str(path),'targets':sorted(owners)})
    for data in targets.values():
        name = data['name']
        if name not in CHECKED_TARGETS:
            continue
        selected = set()
        for dependency in data.get('dependencies', []):
            dest = targets.get(dependency['id'], {}).get('name')
            if dest in PROJECT_MODULES.values():
                selected.add(dest)
            if dest in CHECKED_TARGETS and not allowed_edge(name, dest):
                violations.append({'kind':'dependency','from':name,'to':dest})
        if len(selected) > 1:
            violations.append({'kind': 'multiple-project-modules', 'from': name, 'targets': sorted(selected)})
    # Also follow glue/object targets outside MODULES. No private helper may
    # smuggle a project-selected editor plugin back into the generic host.
    isolated_hosts = {'AzureEditor', 'AzureRenderHost', 'AzurePlayerHost', 'AzureEditorBare'}
    editor_plugins = plugin_targets | {name for name in MODULES
                                      if name.startswith('AzureNarrative') or
                                      (name.endswith('Editor') and name != 'AzureEditor')}
    editor_links = set()
    # Libraries supplied by path or -l need not have a CMake target edge.
    # Inspect actual link fragments as well as the dependency graph.
    plugin_names = {name.casefold():name for name in editor_plugins}
    for data in targets.values():
        if data['name'] not in isolated_hosts:
            continue
        for fragment in data.get('link', {}).get('commandFragments', []):
            if fragment.get('role') != 'libraries':
                continue
            library = fragment['fragment'].strip('"').replace(chr(92), '/').rsplit('/', 1)[-1].casefold()
            stem = re.sub(r'\.(?:lib|a|dll|dylib|so(?:\.\d+)*)$', '', library.removeprefix('-l'))
            plugin = plugin_names.get(stem) or plugin_names.get(stem.removeprefix('lib'))
            if plugin:
                editor_links.add((data['name'], plugin))
                violations.append({'kind':'plugin-library','from':data['name'],'to':plugin})
        seen_targets = set()
        todo = [edge['id'] for edge in data.get('dependencies', [])]
        while todo:
            dep = todo.pop()
            if dep in seen_targets or dep not in targets:
                continue
            seen_targets.add(dep)
            if targets[dep]['name'] in editor_plugins:
                pair = data['name'], targets[dep]['name']
                editor_links.add(pair)
                violations.append({'kind': 'dependency', 'from': pair[0], 'to': pair[1]})
            todo.extend(edge['id'] for edge in targets[dep].get('dependencies', []))
    files = set(source_targets)
    for root in (source / 'src', *project_dirs):
        for path in root.rglob('*'):
            if path.suffix in {'.cpp', '.hpp', '.h'}:
                files.add(path.resolve())
    # Configuration and source files are fixed for one check. Keep diagnostics per
    # translation unit while resolving a header's direct edges once per target.
    @lru_cache(maxsize=None)
    def header_text(path):
        return path.read_text(encoding='utf-8-sig') if path.is_file() else ''

    @lru_cache(maxsize=None)
    def local_header(parent, target_name, include):
        roots = (*directories.get(target_name, ()), source/'src', source/'examples',
                 build/'generated'/'catalog'/target_name, build/'generated')
        if parent:
            roots = (parent, *roots)
        for folder in roots:
            candidate = folder / include
            if candidate.is_file():
                return candidate.resolve()
        return None

    @lru_cache(maxsize=None)
    def local_edges(path, target_name):
        edges = []
        for include, quoted in effective_includes(header_text(path), definitions.get(target_name, {})):
            target = local_header(path.parent if quoted else None, target_name, include.replace(chr(92), '/'))
            if target:
                edges.append((include, target))
        return edges

    editor_headers = set()
    # The document codec is shared by the player and the editor. Every
    # translation unit and helper must remain independent of concrete stages.
    neutral = source / 'src/plugins/narrative/document'

    def document_source(path):
        return path.is_relative_to(neutral)

    def document_input(path):
        if not path.is_relative_to(source / 'src'):
            return True
        return document_source(path) or owner(path) in {'AzureNarrative','AzureGameplayContracts'}

    # Clients registering an editor tool should not rebuild for changes in
    # the concrete play loop, live presentation or renderer interface.
    editor_api = {source / 'src' / name for name in (
        'extensions/ExtensionFactories.hpp', 'extensions/EditorExtensions.hpp',
        'editor/EditorContext.hpp', 'editor/EditorSession.hpp', 'editor/plugins/EditorPluginContext.hpp')}
    implementations = {source / 'src' / name for name in (
        'extensions/ExtensionRegistry.hpp', 'extensions/ISceneRenderer.hpp',
        'runtime/GameRuntime.hpp', 'runtime/PresentationRuntime.hpp', 'render/RenderViewContext.hpp')}
    exclusions = contract_exclusions(source / 'src')
    stage_edges = set()
    api_edges = set()
    include_count = 0
    for entry in sorted(files):
        users = source_targets.get(entry) or ({owner(entry)} if owner(entry) else set())
        checked_document = document_source(entry)
        excluded = exclusions.get(entry, ())
        if entry in editor_api and not users:
            users = {'AzureEditor'}
        for user in users:
            seen = set()
            pending = [entry]
            while pending:
                current = pending.pop()
                if current in seen:
                    continue
                seen.add(current)
                for include, target in local_edges(current, user):
                    include_count += 1
                    if target in excluded:
                        violations.append({'kind': 'contract-include', 'entry': str(entry.relative_to(source)),
                                           'file': str(current), 'include': include})
                    if entry in editor_api and target in implementations:
                        api_edges.add((str(entry), str(target)))
                        violations.append({'kind':'editor-api', 'entry':str(entry), 'file':str(current),
                                           'include':include})
                    if checked_document and not document_input(target):
                        stage_edges.add((str(entry),str(target)))
                        violations.append({'kind':'document-stage', 'entry':str(entry), 'file':str(current),
                                           'include':include})
                    owners = source_targets.get(target) or ({owner(target)} if owner(target) else set())
                    if user in isolated_hosts and (source_area(target) == 'plugins' or owners & editor_plugins):
                        editor_headers.add((user, str(target)))
                        if not owners & CHECKED_TARGETS:
                            violations.append({'kind':'include','from':user,'to':'plugin',
                                               'file':str(current),'include':include})
                    for dest in owners:
                        if dest in CHECKED_TARGETS and not allowed_include(user, dest):
                            violations.append({'kind':'include','from':user,'to':dest,'entry':str(entry.relative_to(source)) if entry.is_relative_to(source) else str(entry),
                                               'file':str(current),'include':include})
                    pending.append(target)
    compiled = {}
    if ninja:
        from .editor_compiler_dependencies import compiler_audit
        # The optional plugin targets can exist in the project but be absent
        # from both products. Audit their objects when actually selected.
        selected = {targets[dep['id']]['name'] for product in targets.values()
                    if product['name'] in {'AzureRender', 'AzurePlayer'}
                    for dep in product.get('dependencies', []) if dep['id'] in targets}
        neutral_targets = {'AzureNarrativeDocuments', 'AzureNarrative', 'AzureGameplayContracts'}
        audited = isolated_hosts | (neutral_targets & selected)
        counts = {data['name']: sum('compileGroupIndex' in item for item in data['sources'])
                  for data in targets.values() if data['name'] in audited}

        def forbidden(host, path):
            if host == 'AzureNarrativeDocuments':
                return not document_input(path)
            if host in neutral_targets:
                return owner(path) not in allowed_modules(host)
            return source_area(path) in {'plugins', 'narrative'} or owner(path) in editor_plugins

        compiled, problems = compiler_audit(ninja, source, build, counts, forbidden)
        for issue in problems:
            edge = (issue['from'], str(source/issue['file']))
            if issue['from'] in isolated_hosts:
                editor_headers.add(edge)
            elif issue['from'] == 'AzureNarrativeDocuments':
                stage_edges.add(edge)
        violations.extend(problems)
    unique = {json.dumps(v, sort_keys=True):v for v in violations}
    return {'status':'failed' if unique else 'passed', 'targets':len([t for t in targets.values() if t['name'] in CHECKED_TARGETS]),
            'includes':include_count,
            'editorIsolation':{'pluginIncludes':len(editor_headers), 'pluginLinks':len(editor_links)},
            'editorApi':{'headers':len(files & editor_api), 'implementationIncludes':len(api_edges)},
            'compiledHosts':compiled,
            'narrativeIsolation':{'documentStageIncludes':len(stage_edges)},
            'violations':list(unique.values())}

def main():
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--ninja', type=Path, help='Audit all compiled host dependencies after building the hosts')
    args = parser.parse_args()
    try:
        report = check(args.source.resolve(), args.build_dir.resolve(), args.ninja.resolve() if args.ninja else None)
    except (ValueError, KeyError, OSError) as error:
        report = {'status':'failed', 'error':str(error)}
    serialized = json.dumps(report, indent=2)
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(serialized + '\n', encoding='utf-8')
    print(serialized)
    return 0 if report['status'] == 'passed' else 1

if __name__ == '__main__':
    raise SystemExit(main())
