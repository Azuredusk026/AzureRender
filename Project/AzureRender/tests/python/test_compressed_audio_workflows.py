"""Exercise descriptor-driven compressed audio choices through production ImGui."""
import engine_paths
import argparse
import json
from pathlib import Path
import shutil
import tempfile
from create_playable_project import create
from studio_export import export_asset


def run(executable, root):
    root.mkdir(parents=True, exist_ok=True)
    create(root / 'game')
    source = engine_paths.ROOT
    shutil.copy2(source / 'docs/acceptance/g20/evidence/2026-10-12/audio-fixtures/tone.wav', root / 'game/assets/tone.wav')
    results = []
    for format_id in ('opus', 'mp3'):
        output = root / ('压缩音频 🎵 ' + format_id)
        result = export_asset(executable, root, 'tone.wav', output, format_id, bitrate=96000)
        assert result['bitrate'] == 96000 and result['effectiveFrames'] == result['frames'], result
        assert result['encoderDelay'] >= 0 and result['encoderPadding'] >= 0, result
        results.append(dict(format=format_id, bitrate=96000, result=result))
    summary = dict(passed=True, productionUiWorkflows=2, unicodeDestinations=True, results=results, manualReview='P8')
    (root / 'summary.json').write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding='utf-8')
    print(json.dumps(summary, ensure_ascii=True))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument('--executable', type=Path, required=True)
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='azure-compressed-audio-ui-') as temporary:
        run(args.executable.resolve(), args.output.resolve() if args.output else Path(temporary))
