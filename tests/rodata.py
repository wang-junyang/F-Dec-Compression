"""Table 5: only the read-only section of each isolated encoder."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
import sys

Path('build').mkdir(exist_ok=True)
with TemporaryDirectory() as work, open('build/rodata.csv', 'w') as f:
    out = Path(work)/'libraries'
    subprocess.run([sys.executable, 'conversion_study/tools/build.py', '--output', out], check=True)
    print('method,bytes', file=f)
    for key, name in [('fdec','fdec-fastpow'), ('pde','pde'), ('ryu','ryu-shortest')]:
        data = subprocess.check_output(['size','-A',out/name/'encoder.so'], text=True)
        size, = (int(l.split()[1]) for l in data.splitlines() if l.startswith('.rodata '))
        print(key, size)
        print(key, size, file=f, sep=',')
