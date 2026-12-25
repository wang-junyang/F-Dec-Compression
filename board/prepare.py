"""Assemble a local uVision project from the user's own NORENV checkout."""
import argparse
import shutil
import subprocess
import xml.etree.ElementTree as ET
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('bsp', type=Path)
args = parser.parse_args()
revision = 'e4389c8924b69318f10a1d2e78ca03f37d839199'
root = Path(__file__).resolve().parents[1]
out = root/'build/NORENV'
out.mkdir(parents=True)
subprocess.run(['git', '-C', args.bsp.resolve(), 'archive', '--format=tar',
                '-o', root/'build/bsp.tar', revision], check=True)
subprocess.run(['tar', '-xf', root/'build/bsp.tar', '-C', out], check=True)
shutil.copytree(root/'board/NORENV', out, dirs_exist_ok=True)
shutil.copytree(root/'build/headers', out/'Elf/c_export', dirs_exist_ok=True)
project = out/'USER/NORENV.uvprojx'
tree = ET.parse(project)
# The BSP's optional post-build command points at its developer's local drive.
for node in tree.iter():
    if node.tag.startswith('RunUserProg'):
        node.text = '0'
    elif node.tag.startswith('UserProg') and node.tag.endswith('Name'):
        node.text = ''
groups = tree.find('.//Groups')
for g in list(groups):
    if g.findtext('GroupName') not in ('USER','CORE','SYSTEM','HALLIB','HARDWARE','FreeRTOS','MALLOC'):
        groups.remove(g)
        continue
    if g.findtext('GroupName') == 'USER':
        files = g.find('Files')
        for f in list(files):
            if f.findtext('FileName') in ('nfvfs.c','benchmark.c'):
                files.remove(f)
c = tree.find('.//Cads')
c.find('Optim').text = '0'
controls = c.find('VariousControls')
controls.find('MiscControls').text = '--C99 --fpmode=ieee_no_fenv'
controls.find('Define').text += ',FDEC_EXTERNAL_FLASH,FDEC_SCALAR_ONLY,FDEC_ENABLE_INDEX,FDEC_BOARD_FASTPOW,RYU_ONLY_64_BIT_OPS,PAPER_EXPORT_STREAMS=1'
controls.find('IncludePath').text += r';..\Elf\paper_codecs'
g = ET.SubElement(groups,'Group')
ET.SubElement(g,'GroupName').text = 'Paper codecs'
files = ET.SubElement(g,'Files')
codecs = ['utils', 'fdec/fdec','fdec/fdec_decopt','fdec/fdec_index','fdec/fdec_decopt_index','dexor/dexor','chimp/chimp']
codecs += ['elf/elf','selfstar/selfstar']
for name in ['USER/paper_benchmark.c', 'USER/burst.c'] + ['Elf/paper_codecs/'+k+'.c' for k in codecs]:
    if not (out/name).is_file():
        raise FileNotFoundError(name)
    f = ET.SubElement(files,'File')
    ET.SubElement(f,'FileName').text = Path(name).name
    ET.SubElement(f,'FileType').text = '1'
    ET.SubElement(f,'FilePath').text = ('../'+name).replace('/',chr(92))
tree.write(project, encoding='utf-8', xml_declaration=True)
print(project, 'NOR writes disabled. Read board/README.md before enabling.')
