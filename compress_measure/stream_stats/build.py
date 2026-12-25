#!/usr/bin/env python3
import pathlib
import subprocess

ROOT = pathlib.Path(__file__).resolve().parents[2]
FLAGS = ['-std=gnu11', '-O3', '-fPIC', '-fno-tree-vectorize',
         '-fno-tree-loop-vectorize', '-fno-tree-slp-vectorize', '-ffp-contract=off']

def build(out, configs, variants, flags=FLAGS):
    out = out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    for revert, hold in configs:
        for method, defines in variants.items():
            for profile in [False, True]:
                name = f'{method}-r{revert}-h{hold}' + ('-profile' if profile else '')
                cmd = ['gcc', *flags, '-shared', '-iquote', str(ROOT/'compress'),
                       '-iquote', str(ROOT/'compress/fdec')]
                cmd += ['-D'+define for define in defines]
                cmd += [f'-DGAMMA_DEVIATION_LEN={revert}', f'-DFDEC_PRECISION_EXIT_LENGTH={hold}']
                if profile:
                    cmd += ['-DDEBUG', '-DFDEC_PROFILE', f'-DPROFILE_REVERT_LIMIT={revert}',
                            str(ROOT/'compress_measure/stream_stats/profile.c')]
                cmd += [str(ROOT/'compress/fdec/fdec.c'), str(ROOT/'compress/utils.c')]
                if method == 'ryu': cmd += [str(ROOT/'compress/fdec/ryu_adapter.c')]
                cmd += ['-lm', '-o', str(out/(name+'.so'))]
                subprocess.run(cmd, check=True)
