"""Export the paper's vector diagrams from copies of the supplied PPTX slides."""
from pathlib import Path
from shutil import which
from subprocess import run
from tempfile import TemporaryDirectory
from zipfile import ZipFile

from lxml import etree

HERE = Path(__file__).resolve().parent
SOURCE = HERE / 'ppt'
OUTPUT = HERE.parent / 'build/figures'
OUTPUT.mkdir(parents=True, exist_ok=True)
DIAGRAMS = {1: 'source-side', 2: 'representation', 3: 'encoder-flow', 4: 'system', 5: 'group'}
INK, RED = '000000', 'C00000'


def style(xml, number):
    slide = etree.fromstring(xml)
    for p in slide.iterfind('.//{*}p'):
        text = p.find('{*}r/{*}t')
        font = p.find('{*}pPr/{*}defRPr')
        if text is None or font is None:
            continue
        color = font.find('{*}solidFill/{*}srgbClr')
        if text.text == 'First two readings':
            text.text = 'First two samples'
        elif number == 5 and text.text == 'Fixed-width slots enable direct access to each delta':
            text.text = 'Early end after 2 deltas:  FC / FD  clean    FC / FE  skip slot 3'
            font.set('sz', '2210')
        if color is not None and color.get('val') == RED:
            color.set('val', INK)
            if number == 3:
                font.set('i', '1')
    return etree.tostring(slide, encoding='UTF-8', xml_declaration=True, standalone=True)


def export():
    office = which('libreoffice') or which('soffice')
    if not office:
        raise SystemExit('Install LibreOffice and add its program directory to PATH.')
    with TemporaryDirectory() as tmp:
        folder = Path(tmp)
        for number, name in DIAGRAMS.items():
            with ZipFile(SOURCE / (f'{name}.pptx' if number in (2, 4) else f'fig{number:02}.pptx')) as src, \
                    ZipFile(folder / f'{name}.pptx', 'w') as dest:
                for item in src.infolist():
                    data = src.read(item)
                    if number in (3, 5) and item.filename == 'ppt/slides/slide1.xml':
                        data = style(data, number)
                    dest.writestr(item, data)
        run([office, f'-env:UserInstallation={(folder / "profile").as_uri()}',
             '--headless', '--convert-to', 'pdf', '--outdir', OUTPUT, *folder.glob('*.pptx')],
            check=True)


if __name__ == '__main__':
    export()
