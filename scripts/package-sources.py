#!/usr/bin/env python3
"""Create a complete offline source kit from pinned upstream archives."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import shutil
import tarfile
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
LIBIME_SHA = '35531cbdfa19199c7263def3d1ddba3d47696b8e35dd562954b61676e96677ee'


def package(output, freewnn, libime2):
    if output.exists():
        raise ValueError('Use a new output file')
    if hashlib.sha256(libime2.read_bytes()).hexdigest() != LIBIME_SHA:
        raise ValueError('Pinned libIME2 archive mismatch')
    scratch = Path.home() / 'tmp/codex'
    scratch.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='tamago-source-', dir=scratch) as temp:
        stage = Path(temp)
        project = stage / 'project'
        project.mkdir()
        for name in ('src', 'experiments', 'scripts', 'tests', 'config', 'installer', 'assets', 'docs', 'releases'):
            for path in sorted((ROOT / name).rglob('*')):
                if '__pycache__' in path.parts or (name == 'releases' and path.name == 'assets.json'):
                    continue
                if path.is_symlink():
                    raise ValueError('Symlinks are not source-kit inputs')
                if path.is_file():
                    destination = project / path.relative_to(ROOT)
                    destination.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copyfile(path, destination)
        for name in ('VERSION', 'CMakeLists.txt', 'README.md', 'BUILDING.md', 'LICENSE', 'THIRD-PARTY.org', '.gitignore', '.gitattributes'):
            shutil.copyfile(ROOT / name, project / name)
        prepare = runpy.run_path(str(ROOT / 'experiments/libwnn/prepare.py'))['prepare']
        prepare(freewnn, stage / 'upstream/freewnn')
        with tarfile.open(libime2) as archive:
            for member in archive.getmembers():
                if not member.isfile():
                    continue
                parts = Path(member.name).parts[1:]
                if not parts or '..' in parts or Path(member.name).is_absolute():
                    raise ValueError('Unsafe libIME2 member')
                destination = stage / 'upstream/libime2' / Path(*parts)
                destination.parent.mkdir(parents=True, exist_ok=True)
                destination.write_bytes(archive.extractfile(member).read())
        shutil.copyfile(ROOT / 'installer/SOURCE-BUILD.txt', stage / 'BUILD.txt')
        files = {str(p.relative_to(stage)): hashlib.sha256(p.read_bytes()).hexdigest()
                 for p in sorted(stage.rglob('*')) if p.is_file()}
        (stage / 'source-files.json').write_text(json.dumps(files, indent=2, sort_keys=True) + '\n', encoding='utf-8')
        output.parent.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(output, 'x', zipfile.ZIP_DEFLATED) as archive:
            for path in sorted(stage.rglob('*')):
                if path.is_file():
                    entry = zipfile.ZipInfo(str(path.relative_to(stage)), date_time=(2026, 1, 1, 0, 0, 0))
                    entry.compress_type = zipfile.ZIP_DEFLATED
                    entry.external_attr = 0o100644 << 16
                    archive.writestr(entry, path.read_bytes())
    print('SOURCE_KIT_SHA256=' + hashlib.sha256(output.read_bytes()).hexdigest())


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--freewnn', type=Path, required=True)
    parser.add_argument('--libime2', type=Path, required=True)
    args = parser.parse_args()
    package(args.output, args.freewnn, args.libime2)
