"""Fetch only the paper inputs, directly from their providers (see README)."""
import argparse
import hashlib
from pathlib import Path
import shutil
from tempfile import TemporaryDirectory
from urllib.request import urlopen

ROOT = Path(__file__).resolve().parent
ELF = ('https://raw.githubusercontent.com/Spatio-Temporal-Lab/elf/'
       '64e0d6004be322d9d8eaf9931e371df202f1a0eb/src/test/resources/ElfTestData/')
PHYSIONET = {
    's10_run.csv': 'pulse-transit-time-ppg/1.1.0/csv/',
    '01_MNTRL_MC_V1_pos.csv': 'olst-mocap-forceplate-radar/1.0/Raw/MOCAP/01/',
}


def verify(path, expected):
    digest = hashlib.sha256()
    with path.open('rb') as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b''):
            digest.update(chunk)
    if digest.hexdigest() != expected:
        raise ValueError(f'{path}: unexpected SHA-256; no files overwritten')


def fetch(url, dest, expected):
    if dest.exists():
        verify(dest, expected)
        print('Verified', dest)
        return
    print('Fetching', url, flush=True)
    dest.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=dest.parent) as tmp:
        part = Path(tmp) / dest.name
        with urlopen(url, timeout=90) as response, part.open('wb') as out:
            shutil.copyfileobj(response, out)
        verify(part, expected)
        dest.hardlink_to(part)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', nargs='?', type=Path, default=ROOT / 'build/raw')
    parser.add_argument('--with-elf', action='store_true',
                        help='also fetch 21 Elf CSVs; check your rights first (README)')
    args = parser.parse_args()
    for line in (ROOT / 'results/input/raw.sha256').read_text().splitlines():
        expected, name = line.split()
        if name.startswith('Elf/'):
            if not args.with_elf:
                continue
            url = ELF + Path(name).name
        else:
            url = 'https://physionet.org/files/' + PHYSIONET[name] + name
        try:
            fetch(url, args.directory / name, expected)
        except (OSError, ValueError) as exc:
            raise SystemExit(f'{name}: {exc}. Check the source and retry.') from exc
    print('Verified downloads in', args.directory)
    if not args.with_elf:
        print('PhysioNet only. Supply Elf/ separately or see --with-elf.')


if __name__ == '__main__':
    main()
