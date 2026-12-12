"""Resolve only fingerprinted CC0 inputs and a build-only MIT mesh decoder."""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import io
import json
from pathlib import Path
import subprocess
import tarfile
from urllib.request import urlopen

from geometry import Source

BASE = 'https://raw.githubusercontent.com/marginsystems/the-lost-storm/3b798dd4e01ceb52b740c22d04159b9099a36f50/'
FILES = {
    'woman': ('public/models/characters/woman.glb',
              '1419f3235e2d186a13874fda726f57d8b3f3d3f425a4b68696ee4620c52d08d7'),
    'hair': ('public/models/wear/woman/hair.glb',
             '4b110e173054856cb1cce7aeecfe6ec9aaaa67477ddafac16a0de9591095bea4'),
    'ranger': ('public/models/wear/woman/ranger.glb',
               '9961bcdf6e2cf3f7aa80c536998706008c86d3b551f748f05df7f62e8b78bd54')
}
DECODER = 'https://registry.npmjs.org/meshoptimizer/-/meshoptimizer-0.24.0.tgz'
ARCHIVE_SHA = '27232044b498d45182ee1810b661d1c1d74fff5eb376f9a82febb80482ca3269'
REV = 'a13247003fc836811279f461ac389dd996d5c21e'
ROOT = 'Project/AzureRender/projects/Core3CShowcase/'


def digest(data):
    return hashlib.sha256(data).hexdigest()


def pinned(path, url, fingerprint):
    if path.exists():
        data = path.read_bytes()
    else:
        with urlopen(url, timeout=40) as response:
            data = response.read(16 << 20)
    if digest(data) != fingerprint:
        raise ValueError(f'Invalid input fingerprint at {path}')
    if not path.exists():
        path.write_bytes(data)
    return data


def load(work):
    def fetch(key):
        relative, fingerprint = FILES[key]
        return pinned(work/(key+'.glb'), BASE+relative, fingerprint)

    with ThreadPoolExecutor(3) as pool:
        inputs = dict(zip(FILES, pool.map(fetch, FILES)))
    archive = pinned(work/'meshoptimizer.tgz', DECODER, ARCHIVE_SHA)
    decoder = work/'decoder.mjs'
    with tarfile.open(fileobj=io.BytesIO(archive)) as package:
        decoder.write_bytes(package.extractfile('package/meshopt_decoder.module.js').read())
        (work/'meshoptimizer-LICENSE.md').write_bytes(package.extractfile('package/LICENSE.md').read())
    subprocess.run(['node', Path(__file__).with_name('unpack.mjs'), decoder,
                    *(work/(k+'.glb') for k in inputs)], check=True)
    return {k: Source(v, (work/(k+'.glb.bin')).read_bytes()) for k, v in inputs.items()}


def baseline():
    def tracked(file):
        return subprocess.check_output(['git', 'show', REV+':'+ROOT+file],
                                       cwd=Path(__file__).resolve().parent)

    manifest = json.loads(tracked('ASSET-SOURCES.json'))
    actor = tracked('assets/ranger.glb')
    if digest(actor) != manifest['ranger.glb']['sha256']:
        raise ValueError('Unexpected animation source')
    return Source(actor), json.loads(tracked('assets/locomotion.json')), manifest
