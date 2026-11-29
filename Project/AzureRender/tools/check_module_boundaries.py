"""Check first-party CMake target dependencies and transitive local includes."""
import argparse
import json
from functools import lru_cache
from pathlib import Path
import re

ALLOWED = {
    'AzureUi': set(),
    'AzureScriptingHost': {'AzureFoundation', 'AzureRuntime', 'AzureReflection', 'AzureRenderCore'},
    'AzureLuaScripting': {'AzureFoundation', 'AzureRuntime', 'AzureReflection', 'AzureRenderCore', 'AzureScriptingHost'},
    'AzureManagedScripting': {'AzureFoundation', 'AzureRuntime', 'AzureReflection', 'AzureRenderCore', 'AzureScriptingHost'},
    'AzureDevtools': {'AzureFoundation', 'AzurePlatform', 'AzureRenderCore', 'AzureProcedural'},
    'AzureProcedural': {'AzureFoundation', 'AzureRenderCore'},
    'AzureAI': {'AzureFoundation'},
    'AzureValidation': {'AzureFoundation', 'AzureReflection', 'AzureRenderCore', 'AzureRuntime'},
    'AzureFoundation': set(),
    'AzurePlatform': {'AzureFoundation'},
    'AzureRhi': set(),
    'AzureGraph': {'AzureRhi'},
    'AzureRenderCore': {'AzureFoundation', 'AzureGraph', 'AzureRhi'},
    'AzureReflection': {'AzureFoundation'},
    'AzureRuntime': {'AzureFoundation', 'AzureReflection', 'AzureRenderCore'},
    'AzureGameplay': {'AzureFoundation', 'AzureRenderCore', 'AzureReflection', 'AzureRuntime'},
    'AzureProjectRuntime': {'AzureFoundation', 'AzureRenderCore', 'AzureReflection', 'AzureRuntime', 'AzureGameplay', 'AzureLuaScripting', 'AzureManagedScripting', 'AzureScriptingHost'},
    'AzureEditor': {'AzureUi', 'AzureFoundation', 'AzurePlatform', 'AzureRenderCore', 'AzureReflection', 'AzureRuntime', 'AzureGameplay', 'AzureProjectRuntime', 'AzureAI'},
    'AzureRenderEngine': {'AzureFoundation', 'AzurePlatform', 'AzureRenderCore', 'AzureReflection', 'AzureRuntime', 'AzureGameplay', 'AzureProjectRuntime', 'AzureValidation'},
    'AzurePlayerHost': {'AzureRenderEngine', 'AzureFoundation', 'AzurePlatform', 'AzureRenderCore', 'AzureReflection', 'AzureRuntime', 'AzureGameplay', 'AzureProjectRuntime', 'AzureValidation'},
    'AzureRenderHost': {'AzureRenderEngine', 'AzureUi', 'AzureFoundation', 'AzurePlatform', 'AzureRenderCore', 'AzureReflection', 'AzureRuntime', 'AzureEditor', 'AzureGameplay', 'AzureProjectRuntime', 'AzureValidation', 'AzureAI', 'AzureDevtools', 'AzureProcedural'},
}

# These object targets are shipped as part of the same SDK library.
RENDER_CORE_OBJECTS = {'AzureRenderFeatures'}
# Render core exposes graph and device types in its public frame and pipeline APIs.
for dependencies in ALLOWED.values():
    if 'AzureRenderCore' in dependencies:
        dependencies.update({'AzureGraph','AzureRhi'})
CHECKED_TARGETS = ALLOWED.keys() | RENDER_CORE_OBJECTS


def allowed_edge(source, destination):
    source_module = 'AzureRenderCore' if source in RENDER_CORE_OBJECTS else source
    destination_module = 'AzureRenderCore' if destination in RENDER_CORE_OBJECTS else destination
    return source_module == destination_module or destination_module in ALLOWED[source_module]


# CMake's codemodel includes the script libraries linked through project assembly.
# Header ownership still prevents runtime core from consuming backend headers.
for script_consumer in ('AzureEditor','AzurePlayerHost','AzureRenderHost','AzureRenderEngine'):
    ALLOWED[script_consumer].update({'AzureScriptingHost','AzureLuaScripting','AzureManagedScripting'})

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
        if match and False not in branches:
            yield match[1]

def owner(path):
    parts = path.parts
    if 'src' not in parts:
        return None
    tail = parts[parts.index('src') + 1:]
    if not tail:
        return None
    area = tail[0]
    if area=='rhi': return 'AzureRhi'
    if area=='render' and path.name in {'RenderGraph.hpp','TransientResourcePool.hpp'}: return 'AzureGraph'
    if area=='runtime' and path.name=='ScriptRuntime.hpp':
        return 'AzureLuaScripting'
    if area=='scripting':
        if len(tail)>1 and tail[1]=='lua':return 'AzureLuaScripting'
        if len(tail)>1 and tail[1]=='dotnet':return 'AzureManagedScripting'
        return 'AzureScriptingHost'
    if area == 'assets' and len(tail)>1 and tail[1]=='generators':
        return 'AzureProcedural'
    if area == 'devtools':
        return 'AzureDevtools'
    if area == 'ai':
        return 'AzureAI'
    if area == 'validation':
        return 'AzureValidation'
    if area == 'gameplay':
        return 'AzureGameplay'
    if area == 'app' and path.name.startswith('ProjectRuntimeAssembly'):
        return 'AzureProjectRuntime'
    if area == 'ecs' or (area == 'reflection' and path.name == 'Annotations.hpp'):
        return None  # Shared value contracts contain no runtime implementation.
    if area == 'extensions':
        if path.name in {'ExtensionDescriptor.hpp', 'IEditorPanel.hpp', 'SceneType.hpp'}:
            return None
        return 'AzureRenderCore'
    if area == 'diagnostics':
        return 'AzureRenderCore' if path.name.startswith('GpuCapability') else 'AzureFoundation'
    return {'foundation':'AzureFoundation', 'resources':'AzureFoundation', 'platform':'AzurePlatform', 'reflection':'AzureReflection',
            'ui':'AzureUi', 'runtime':'AzureRuntime', 'editor':'AzureEditor', 'assets':'AzureRenderCore',
            'render':'AzureRenderCore', 'rhi':'AzureRenderCore', 'scene':'AzureRenderCore',
            'scenes':'AzureRenderCore'}.get(area)

def check(source, build):
    reply = build / '.cmake/api/v1/reply'
    models = sorted(reply.glob('codemodel-v2*.json'), key=lambda p:p.stat().st_mtime_ns)
    if not models:
        raise ValueError('CMake codemodel missing; configure after creating the File API query')
    model = json.loads(models[-1].read_text(encoding='utf-8'))
    violations = []
    source_targets = {}
    host_sources = {}
    targets = {}
    definitions = {}
    for configuration in model['configurations']:
        for reference in configuration['targets']:
            data = json.loads((reply / reference['jsonFile']).read_text(encoding='utf-8'))
            targets[reference['id']] = data
            definitions[data['name']] = {record['define'].split('=',1)[0]:record['define'].split('=',1)[1] if '=' in record['define'] else '1'
                                         for group in data.get('compileGroups',[]) for record in group.get('defines',[])}
            for record in data.get('sources', []):
                path = Path(record['path'])
                if not path.is_absolute():
                    path = (build if record.get('isGenerated') else source) / path
                if path.suffix not in {'.cpp', '.hpp', '.h'}:
                    continue
                path = path.resolve()
                if data['name'] in CHECKED_TARGETS:
                    source_targets.setdefault(path, set()).add(data['name'])
                if path.parent == source/'src/app' and path.suffix == '.cpp' and 'compileGroupIndex' in record:
                    host_sources.setdefault(path, set()).add(data['name'])
    for path, owners in host_sources.items():
        if len(owners) > 1:
            violations.append({'kind':'duplicate-host-compilation','file':str(path),'targets':sorted(owners)})
    for data in targets.values():
        name = data['name']
        if name not in CHECKED_TARGETS:
            continue
        for dependency in data.get('dependencies', []):
            dest = targets.get(dependency['id'], {}).get('name')
            if dest in CHECKED_TARGETS and not allowed_edge(name, dest):
                violations.append({'kind':'dependency','from':name,'to':dest})
    files = set(source_targets)
    for path in (source/'src').rglob('*'):
        if path.suffix in {'.cpp', '.hpp', '.h'}:
            files.add(path.resolve())
    # Configuration and source files are fixed for one check. Keep diagnostics per
    # translation unit while resolving a header's direct edges once per target.
    @lru_cache(maxsize=None)
    def header_text(path):
        return path.read_text(encoding='utf-8-sig') if path.is_file() else ''

    @lru_cache(maxsize=None)
    def local_edges(path, target_name):
        edges = []
        for include in effective_includes(header_text(path), definitions.get(target_name, {})):
            candidates = (path.parent/include, source/'src'/include, build/'generated'/include)
            target = next((candidate.resolve() for candidate in candidates if candidate.is_file()), None)
            if target:
                edges.append((include, target))
        return edges

    include_count = 0
    for entry in sorted(files):
        users = source_targets.get(entry) or ({owner(entry)} if owner(entry) else set())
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
                    owners = source_targets.get(target) or ({owner(target)} if owner(target) else set())
                    for dest in owners:
                        if dest in CHECKED_TARGETS and not allowed_edge(user, dest):
                            violations.append({'kind':'include','from':user,'to':dest,'entry':str(entry.relative_to(source)) if entry.is_relative_to(source) else str(entry),
                                               'file':str(current),'include':include})
                    pending.append(target)
    unique = {json.dumps(v, sort_keys=True):v for v in violations}
    return {'status':'failed' if unique else 'passed', 'targets':len([t for t in targets.values() if t['name'] in CHECKED_TARGETS]),
            'includes':include_count, 'violations':list(unique.values())}

def main():
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    try:
        report = check(args.source.resolve(), args.build_dir.resolve())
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
