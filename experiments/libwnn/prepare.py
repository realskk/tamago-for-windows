#!/usr/bin/env python3
"""固定版から辞書を含めず展開し、Windows 用差分を適用する。"""
import argparse
import hashlib
from pathlib import Path
import subprocess
import tarfile

SHA256 = 'df9523b2eea7cbc94d9d01c19a01394abe3b648c5ec3f1259adac06fc8ecbb86'
PREFIX = 'FreeWnn-1.1.1-a021/'
PARTS = ('Wnn/include/', 'Wnn/jlib/', 'Wnn/etc/')


def prepare(archive, destination):
    if hashlib.sha256(archive.read_bytes()).hexdigest() != SHA256:
        raise SystemExit('FreeWnn archive SHA256 mismatch')
    destination.mkdir(parents=True, exist_ok=True)
    with tarfile.open(archive) as package:
        for member in package.getmembers():
            if not member.isfile() or not member.name.startswith(PREFIX):
                continue
            relative = member.name[len(PREFIX):]
            if relative != 'COPYING.LIB' and not relative.startswith(PARTS):
                continue
            # 展開先と種類を限定し、リンクや親ディレクトリ参照を持ち込まない。
            if '..' in Path(relative).parts or Path(relative).is_absolute():
                raise SystemExit('Unsafe archive member')
            target = destination / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(package.extractfile(member).read())
    patch = Path(__file__).with_name('windows.patch')
    subprocess.run(['git', 'apply', '--check', str(patch)], cwd=destination, check=True)
    subprocess.run(['git', 'apply', str(patch)], cwd=destination, check=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('archive', type=Path)
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    prepare(args.archive, args.destination)
