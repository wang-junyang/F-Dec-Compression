#!/usr/bin/env python3
"""Build three normal-table encoder libraries, without overwriting an output tree."""
import argparse
import hashlib
import json
import pathlib
import shutil
import subprocess

STUDY = pathlib.Path(__file__).resolve().parents[1]
ROOT = STUDY.parent
METHODS = {
    'fdec-fastpow': ('fdec.c', ['-DSTUDY_FDEC_FASTPOW=1']),
    'pde': ('pde.c', []),
    'ryu-shortest': ('ryu.c', []),
}
FLAGS = ['-Os', '-g', '-fstack-usage', '-flto', '-fvisibility=hidden',
         '-ffunction-sections', '-fdata-sections', '-fno-fast-math',
         '-fno-associative-math', '-ffp-contract=off', '-fPIC', '-DNDEBUG',
         '-fno-tree-vectorize', '-fno-tree-loop-vectorize', '-fno-tree-slp-vectorize']


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=pathlib.Path, default=STUDY / 'build/current')
    args = parser.parse_args()
    output = args.output.resolve()
    if output.exists():
        parser.error(f'refusing to overwrite existing output: {output}; choose a new --output')
    compilers = {name: shutil.which(name) for name in ['gcc']}
    if not all(compilers.values()):
        parser.error('gcc is required')
    versions = {name: subprocess.check_output([exe, '--version'], text=True).splitlines()[0]
                for name, exe in compilers.items()}
    sources = list((STUDY / 'encoders').glob('*'))
    sources += [pathlib.Path(__file__).resolve()]
    sources += [p for p in (STUDY / 'vendor').rglob('*') if p.is_file() and '.git' not in p.parts]
    hashes = {str(p.relative_to(ROOT)): sha(p) for p in sorted(sources) if p.is_file()}
    tree_sha = hashlib.sha256(json.dumps(hashes, sort_keys=True).encode()).hexdigest()
    flags = FLAGS
    output.mkdir(parents=True)
    exports = output / 'exports.map'
    exports.write_text('{ global: study_encode; local: *; };\n')
    manifest = {'schema_version': 1, 'kind': 'isolated_encoders', 'optimization': '-Os',
                'sanitize': False, 'power_policy': 'normal tables; no table-free variant',
                'representation_bytes': 56, 'exported_abi': 'study_encode',
                'ryu_output': 'tuple',
                'compilers': {name: {'executable': exe, 'description': versions[name], 'sha256': sha(pathlib.Path(exe))}
                              for name, exe in compilers.items()},
                'flags': flags, 'common_flags': flags, 'source_sha256': hashes, 'source_tree_sha256': tree_sha,
                'methods': {}}

    def run(cmd, cwd, log):
        result = subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        log.write_text(result.stdout)
        if result.returncode:
            raise RuntimeError(f'build failed ({result.returncode}); see {log}')

    try:
        for name, (filename, defines) in METHODS.items():
            directory = output / name
            directory.mkdir()
            source = STUDY / 'encoders' / filename
            compile_cmd = [compilers['gcc'], '-std=c11', *flags, '-Wall', '-Wextra',
                           '-I' + str(STUDY / 'vendor/ryu'),
                           *defines, '-c', str(source), '-o', 'encoder.o']
            link_cmd = [compilers['gcc'], *flags, '-shared', '-nostartfiles', '-save-temps',
                        'encoder.o', '-Wl,--gc-sections', '-Wl,--version-script=' + str(exports),
                        '-Wl,-Map=link.map', '-lm', '-o', 'encoder.so']
            item = {'source': str(source.relative_to(ROOT)), 'library': name + '/encoder.so',
                    'compile_flags': compile_cmd[1:-4], 'commands': [compile_cmd, link_cmd],
                    'working_directory': name, 'source_tree_sha256': tree_sha}
            manifest['methods'][name] = item
            run(compile_cmd, directory, directory / 'compile.log')
            run(link_cmd, directory, directory / 'link.log')
            item['library_sha256'] = sha(directory / 'encoder.so')
            item['sha256'] = item['library_sha256']
            item['stack_usage'] = [name + '/' + p.name for p in directory.glob('*.su') if p.stat().st_size]
            item['complete'] = True
            (directory / 'manifest.json').write_text(json.dumps({**item, 'compilers': manifest['compilers'],
                'source_sha256': hashes, 'power_policy': manifest['power_policy']}, indent=2) + '\n')
        manifest['complete'] = True
    finally:
        (output / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    print(output / 'manifest.json')


if __name__ == '__main__':
    main()
