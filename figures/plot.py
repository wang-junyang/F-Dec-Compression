"""Rebuild the paper's empirical figures from the archived measurements."""
import csv
import json
from pathlib import Path
import matplotlib as mpl
import matplotlib.pyplot as plt
import numpy as np
from matplotlib.patches import Rectangle

import os
BASE = Path(__file__).resolve().parents[1]
HERE = BASE / 'build/figures'
HERE.mkdir(parents=True, exist_ok=True)
ROOT = Path(os.getenv('RESULTS', BASE / 'results'))
DATA = json.loads((ROOT / 'analysis/paper-results.json').read_text())['datasets']
NAMES = [d['dataset'] for d in DATA]
LABELS = {'Multi-motion': 'Run-accel', 'Pulse-transit': 'Actuator-X'}
F = [d['features'] for d in DATA]
ink, sea, rust, light = '#000000', '#ADD9D3', '#F1BFA6', '#B9CEED'
grid, tint, summary = '#DDDDDD', '#F3F3F3', '#C00000'
INK, SEA, RUST = ink, '#31867F', '#B76438'
mpl.rcParams.update({'font.size': 7.6, 'font.family': 'serif', 'pdf.fonttype': 42,
                     'font.serif': ['Times New Roman', 'Liberation Serif', 'DejaVu Serif'],
                     'text.color': INK, 'axes.labelcolor': INK, 'axes.edgecolor': INK,
                     'xtick.color': INK, 'ytick.color': INK, 'axes.titlecolor': INK,
                     'axes.spines.top': False, 'axes.spines.right': False,
                     'axes.spines.left': False, 'axes.linewidth': .5, 'xtick.major.size': 2,
                     'ytick.major.size': 0, 'legend.frameon': False, 'legend.fontsize': 7})


def save(fig, name):
    fig.savefig(HERE / (name + '.pdf'), metadata={'CreationDate': None})
    plt.close(fig)


def histmean(hist):
    return sum(int(k) * v for k, v in hist.items()) / sum(hist.values())


def locality():
    values = []
    for f in F:
        digits = [sum(n for k, n in f['digits'].items() if lo <= int(k) <= hi)
                  for lo, hi in [(1, 6), (7, 15), (16, 17)]]
        assert sum(digits) == f['finite_nonzero']
        values.append([*(100 * n / sum(digits) for n in digits),
                       100 * f['same_scale'] / f['pairs'],
                       100 * f['runs'].get('1', 0) / sum(f['runs'].values()),
                       histmean(f['integer_width']), histmean(f['delta_width'])])
    v = np.array(values)
    assert np.count_nonzero(v[:, 2] == 0) == 20
    assert np.allclose(v.mean(axis=0)[3:], [74.35, 57.16, 20.28, 14.05], atol=.005)
    save(render_locality([LABELS.get(n, n) for n in NAMES], v), 'locality')


W,H=505.2,196

def render_locality(names, v):
    fig=plt.figure(figsize=(W/72,H/72))
    ax=fig.add_axes([0,0,1,1],xlim=(103,W),ylim=(H,0))
    ax.axis('off')
    def txt(x,y,s,size=7,b=False,ha='center',italic=False):
        ax.text(x,y,s,ha=ha,va='center',fontsize=size,color=ink,
                fontweight='bold' if b else 'normal',fontstyle='italic' if italic else 'normal')
    def rect(x,y,w,h,c):
        ax.add_patch(Rectangle((x,y),w,h,fc=c,ec='none',zorder=0.5 if w==W-103 else 1))
        if c in (sea, light, rust) and w > 0:
            from stripes import segments
            scale = W / (W-103)
            for x1,y1,x2,y2,color in segments(x*scale,y,w*scale,h,c):
                ax.plot([x1/scale,x2/scale],[y1,y2],color=color,lw=.36,
                        solid_capstyle='butt',zorder=1.1)
    def line(x,y,u,t,c='#DDDDDD',lw=.35):ax.plot([x,u],[y,t],color=c,lw=lw,zorder=0.9)
    def mark(x,y,s,c):
        ax.plot(x,y,s,ms=3.2,mew=.9,mfc=c if s=='o' else 'white',mec=c)
    for x,title in [(203,'(a) Significant decimal digits'),(324,'(b) Decimal exponents often match'),(451,'(c) Count and difference widths')]:
        txt(x,5,title,8,True)
    for x,t,c in [(160,'1–6',sea),(186,'7–15',light),(216,'16–17',rust)]:
        rect(x,12,8,4.6,c);txt(x+10,14,t,ha='left')
    txt(289,14,'Pairs sharing exponent')
    txt(359,14,'Single-value runs')
    for x,m,t,c in [(406,'s','Count',rust),(445,'o','Zig-zag delta',sea)]:
        mark(x,14,m,c);txt(x+6,14,t,ha='left')
    txt(203,23,'≤15 digits in 20 of 23 series',7,True,italic=True)
    txt(289,23,'Mean 74.35%',7,True,italic=True)
    txt(359,23,'Mean 57.16%',7,True,italic=True)
    txt(451,23,'Mean 20.28 → 14.05 bits',7,True,italic=True)
    txt(155,23,'Series',7.5,True,ha='right')
    top=28.5
    step=6.8
    end=top+23*step
    for i in range(len(names)):
        rect(103,top+i*step,W-103,step,tint if i%2 else '#FFFFFF')
    for x,w,m in [(160,86,100),(260,58,100),(330,58,100),(403,96,52)]:
        for k in ([0,50,100] if m==100 else [0,10,20,30,40,50]):
            a=x+w*k/m
            line(a,top,a,end)
            txt(a,end+6,str(k)+('%' if k==100 else ''),ha='right' if k==100 else 'center')
        line(x,end,x+w,end,'#555555',.45)
    for i,(n,(a,b,c,m,l,j,z)) in enumerate(zip(names,v)):
        y=top+step*(i+.5)
        txt(155,y,n,ha='right')
        x=160
        for f,col in [(a,sea),(b,light),(c,rust)]:
            rect(x,y-2.1,f*.86,4.2,col);x+=f*.86
        rect(260,y-1.95,m*.58,3.9,sea)
        rect(330,y-1.95,l*.58,3.9,rust)
        u,t=403+j*96/52,403+z*96/52
        dy=1.35 if abs(u-t)<4 else 0
        line(u,y-dy,t,y+dy,'#888888',.75)
        mark(u,y-dy,'s',rust);mark(t,y+dy,'o',sea)
    return fig
EVAL = ROOT
BOARD = EVAL / 'board'
CODECS = ['chimp', 'elf', 'selfstar', 'dexor', 'fdec', 'avx2']
DISPLAY = ['Chimp', 'Elf', r'\self{}', 'DeXOR', 'F-Dec', 'F-Dec-DO']


def rows(path):
    with path.open(encoding='utf-8-sig') as f:
        return list(csv.DictReader(f))


REVIEW = EVAL / 'analysis'
PAPER_EVAL = EVAL / 'pc'


def pc(codec, conversion=False):
    path = PAPER_EVAL / ('conversion-files.csv' if conversion else 'files.csv')
    records = [r for r in rows(path) if r['opt'] == 'O3' and r['method'] == codec]
    order = {name: i for i, name in enumerate(NAMES)}
    records.sort(key=lambda r: order[r['dataset']])
    assert [r['dataset'] for r in records] == NAMES
    for d, r in zip(DATA, records):
        assert int(r['n']) == d['n']
        if codec in ('fdec', 'ryu', 'pde'):
            assert r['sha256'] == d['PDE' if codec == 'pde' else 'R4']['sha256']
    ratio, enc, dec = np.array([[float(r[k]) for k in ['ratio', 'encode', 'decode']]
                               for r in records]).T
    return np.array([ratio, 64/ratio, enc, dec])




def table(name, contents):
    (HERE / (name + '.tex')).write_text('% Generated by figures/plot.py\n' + '\n'.join(contents) + '\n')


def fmt(x):
    return f'{x:.2f}'


def ranked(values, maximize=False):
    """Rank distinct unrounded measurements; tied values share the same mark."""
    order = sorted(set(values), reverse=maximize)
    cells = []
    for x in values:
        text = fmt(x)
        if x == order[0]:
            text = r'\textbf{' + text + '}'
        elif x == order[1]:
            text = r'\underline{' + text + '}'
        cells.append(text)
    return cells


def detailed_table(master, means):
    # Match Figure 2. Keep the column key and the data tied to the same file names.
    abbreviations = {
        'Air-pressure': 'AP', 'Air-sensor': 'AS', 'Basel-temp': 'BT', 'Basel-wind': 'BW',
        'Bird-migration': 'BM', 'Bitcoin-price': 'BP', 'Blockchain-tr': 'BC',
        'City-lat': 'CLa', 'City-lon': 'CLo', 'City-temp': 'CT', 'Dew-point-temp': 'DP',
        'Food-price': 'FP', 'IR-bio-temp': 'IR', 'PM10-dust': 'PM', 'POI-lat': 'PLa',
        'POI-lon': 'PLo', 'SSD-bench': 'SB', 'Stocks-DE': 'DE', 'Stocks-UK': 'UK',
        'Stocks-USA': 'US', 'Wind-Speed': 'WS', 'Run-accel': 'RA', 'Actuator-X': 'AX',
    }
    names = [LABELS.get(name, name) for name in NAMES]
    tags = [abbreviations[n] for n in names]
    assert len(set(tags)) == len(names) == 23 and all(d['n'] % 1000 == 0 for d in DATA)
    header = r'\multicolumn{2}{@{}l}{Series} & ' + ' & '.join(
        r'\textsf{' + tag + '}' for tag in tags) + r' & Mean\\'
    lines = [header]
    for k, label in [(0, r'Ratio ($\times$) $\uparrow$'), (2, r'Encode (ns/value) $\downarrow$'),
                     (3, r'Decode (ns/value) $\downarrow$')]:
        lines.append(r'\midrule')
        columns = [ranked(x, k == 0) for x in master[:, k].T]
        columns.append(ranked(means[:, k], k == 0))
        for i, name in enumerate(DISPLAY):
            metric = (r'\multirow{6}{*}{\rotatebox{90}{\fontsize{5.9}{7}\selectfont\sffamily ' + label + '}}') if i == 0 else ''
            method = r'\band\textbf{' + name + '}' if i >= 4 else name
            cells = [metric, method] + [column[i] for column in columns]
            lines.append(' & '.join(cells) + r'\\')
    table('detailed-rows', lines)
    table('detailed-key', [r'\quad '.join(r'\mbox{\textsf{' + tag + r'}~' + n + '}'
                                         for tag, n in zip(tags, names))])


def conversion_table():
    audit = json.loads((ROOT / 'analysis/converter-audit.json').read_text())
    methods = ('fdec', 'pde', 'ryu')
    assert set(audit) == set(NAMES)
    for d in DATA:
        r = audit[d['dataset']]
        assert r['n'] == d['n'] and 0 < r['common'] <= r['reference'] <= r['nonzero']
        for m in methods:
            path = d['PDE' if m == 'pde' else 'R4']
            assert r[m]['r4']['sha256'] == path['sha256']
            assert r[m]['r4']['total'] == 8 * path['bytes']
        assert r['fdec']['r0']['total'] == 8 * d['R0']['bytes']
        assert r['fdec']['r0'] == r['ryu']['r0'] and r['fdec']['r4'] == r['ryu']['r4']
        assert r['pde']['rejected_pair_mismatches'] == r['reciprocal_misses']
    assert fmt(100 * np.mean([r['reciprocal_misses'] / r['fractional'] for r in audit.values()])) == '26.70'
    timing = np.stack([pc(m, conversion=True).mean(axis=1) for m in methods]).T
    lines = []

    def row(label, values):
        lines.append(' & '.join([label] + [fmt(v) if v is not None else '---' for v in values]) + r'\\')

    def means(metric):
        return [np.mean([metric(r, r[m]) for r in audit.values()]) for m in methods]

    matches = means(lambda r, m: 100 * m['matches'] / r['reference'])
    row(r'Match with \ryu{} (\%)', [*matches[:2], None])
    row('Candidate count width (bits)', means(lambda r, m: m['count_width']))
    lines.append(r'\midrule')
    for limit in (0, 4):
        row(r'Exponent changes (\%), $R=' + str(limit) + '$',
            means(lambda r, m: 100 * m[f'r{limit}']['changes'] / (r['n'] - 1)))
    row('Exponent records (bits/value)', means(lambda r, m: m['r4']['exponent'] / r['n']))
    row('Difference payload (bits/value)', means(lambda r, m: m['r4']['payload'] / r['n']))
    row('Width fields (bits/value)', means(lambda r, m: m['r4']['width'] / r['n']))
    row('Other fields and padding (bits/value)', means(
        lambda r, m: (m['r4']['total'] - sum(m['r4'][k] for k in ('exponent', 'payload', 'width'))) / r['n']))
    row('Total size (bits/value)', timing[1])
    row(r'Compression ratio ($\times$)', timing[0])
    lines.append(r'\midrule')
    row('Encode (ns/value)', timing[2])
    row('Decode (ns/value)', timing[3])
    table('conversion-rows', lines)


def tables():
    master = np.stack([pc(c) for c in CODECS])
    means = master.mean(axis=2)
    assert np.allclose(master[-2,0], [8*d['n']/d['R4']['bytes'] for d in DATA])
    assert (master[-2,0] > master[-3,0]).sum() == 21
    assert sum(d['n'] for d in DATA) == 1925000
    detailed_table(master, means)
    conversion_table()


def board_tables():
    b = {(r['algorithm'], r['medium']): r for r in rows(BOARD / 'codec_summary.csv')}
    memory = {r['algorithm']: r for r in rows(BOARD / 'memory_paper.csv')}
    assert all(int(r['datasets']) == 23 for r in b.values())
    out, footprint = [], []
    methods = ['binary64', 'Chimp', 'Elf', 'SElf*', 'DeXOR-checked', 'F-Dec', 'F-Dec-DO-scalar']
    for name, title in zip(methods, ['binary64', *DISPLAY]):
        if name.startswith('F-Dec'):
            title = r'\methodshade\textbf{' + title + '}'
        entry = [title, fmt(float(b[name, 'ram']['ratio_mean']))]
        for medium in ['ram', 'nor']:
            entry += [fmt(float(b[name, medium][k + '_us_per_value_mean'])) for k in ['encode', 'decode']]
        out.append(' & '.join(entry) + r'\\')
        if name == 'binary64':
            continue
        m = memory[name]
        fields = [int(m[k]) for k in ('encode_code', 'decode_code', 'unique_code', 'static',
                                      'estimated_encode_stack', 'estimated_decode_stack', 'total_excluding_heap')]
        assert fields[6] == fields[2] + fields[3] + max(fields[4:6])
        footprint.append(' & '.join([title] + [f'{x:,}' for x in fields]) + r'\\')
    table('board-rows', out)
    table('memory-rows', footprint)


def savings():
    records = rows(REVIEW / 'reuse.csv')
    limits = [0, 1, 2, 4, 8, 16, 32, 64, 256]
    sweep = {}
    for limit in limits:
        group = [r for r in records if int(r['limit']) == limit]
        assert [r['dataset'] for r in group] == NAMES
        values = []
        for r, d in zip(group, DATA):
            n, size = int(r['n']), int(r['bytes'])
            fields = [int(r[k + '_bits']) for k in ('exponent', 'payload', 'width', 'other')]
            assert n == d['n'] and sum(fields) == 8 * size
            if limit in (0, 4):
                assert size == d[f'R{limit}']['bytes']
            values.append([8 * size / n, *(b / n for b in fields)])
        sweep[limit] = np.array(values)

    a = np.array([v.mean(axis=0) for v in sweep.values()])
    assert np.allclose(a[:, 0], a[:, 1:].sum(axis=1))
    assert limits[a[:, 0].argmin()] == 16
    costs = {limit: row[1:] for limit, row in zip(limits, a)}
    assert np.ptp(a[:, 4]) < .001
    from evaluation_plots import savings as draw_savings
    draw_savings(a[:, 0], [(costs[4]-costs[0])[:3], (costs[256]-costs[16])[:3]])


def nor():
    raw = rows(BOARD / 'codec_by_dataset.csv')
    indexed = {(r['algorithm'], r['dataset']): r for r in raw if r['medium'] == 'nor'}
    names = sorted(k for a, k in indexed if a == 'binary64')
    assert len(names) == 23 and sum(int(indexed['binary64', n]['values']) for n in names) == 41200
    from evaluation_plots import nor as draw_nor
    series = []
    for method in ('F-Dec', 'F-Dec-DO-scalar'):
        x, y = [], []
        for name in names:
            r, ref = indexed[method, name], indexed['binary64', name]
            assert r['values'] == ref['values'] and r['checked'] == ref['checked'] == 'True'
            x.append(float(r['bits_per_value']))
            y.append(float(r['encode_us_per_value']) - float(ref['encode_us_per_value']))
        assert min(x) >= 0 and max(x) <= 70 and min(y) > -22 and max(y) < 55
        series.append((x, y))
    draw_nor(series)


def decoding():
    data = np.stack([pc(m) for m in ('fdec', 'scalar', 'avx2')])
    assert np.array_equal(data[1, 1], data[2, 1])
    steps = rows(ROOT / 'analysis/widths.csv')
    fig, (left, right) = plt.subplots(1, 2, figsize=(3.4, 1.62))
    fig.subplots_adjust(left=.17, right=.98, bottom=.235, top=.80, wspace=.42)
    left.set_title('(a) Server decoding', fontsize=8, weight='bold')
    left.set(xlim=(0, 8), ylim=(2.35, -.76), xticks=range(0, 9, 2), xlabel='Time (ns/value)')
    left.set_yticks([0, 1, 2], ['F-Dec', 'F-Dec-DO\n(C)', 'F-Dec-DO\n(AVX2)'], fontsize=7.1)
    left.tick_params(axis='y', pad=2)
    for i, values in enumerate(data[:, 3]):
        lo, q1, median, q3, hi = np.percentile(values, [0, 25, 50, 75, 100])
        left.plot([lo, hi], [i, i], color=ink, lw=.6, marker='|', ms=4, mew=.6)
        left.barh(i, q3-q1, left=q1, height=.32, color=sea, ec=ink, lw=.55, zorder=3)
        left.vlines(median, i-.16, i+.16, lw=.85, color=ink, zorder=4)
        left.text(4, i-.2, ('Mean ' if i == 0 else '') + fmt(values.mean()),
                  fontsize=7.2, va='bottom', ha='center')
    right.set_title('(b) Width rounding', fontsize=8, weight='bold')
    right.set(xlim=(24.10, 25.26), ylim=(1.27, 3.17), yticks=[1.5, 2, 2.5, 3],
              xticks=[24.2, 24.6, 25.0], xlabel='Size (bits/value)', ylabel='AVX2 (ns/value)')
    right.spines['left'].set_visible(True)
    right.tick_params(axis='y', length=2, pad=2)
    for step in (1, 2, 4, 8):
        records = [r for r in steps if r['method'] == 'avx2' and r['parameter'] == 'FDEC_DECOPT_WIDTH_STEP'
                   and int(r['value']) == step]
        assert len(records) == len(NAMES) and {r['dataset'] for r in records} == set(NAMES)
        size = np.mean([8 * int(r['bytes']) / int(r['n']) for r in records])
        time = np.mean([float(r['decode']) for r in records])
        if step == 4:
            assert np.isclose(size, data[2, 1].mean())
        right.scatter(size, time, marker='D' if step == 4 else 'o', s=16, zorder=3,
                      facecolor=rust if step == 4 else sea, edgecolor=ink, linewidth=.6)
        right.annotate('1 bit' if step == 1 else f'{step} bits', (size, time),
                       xytext=(-5 if step == 8 else 5, 0), textcoords='offset points',
                       ha='right' if step == 8 else 'left', va='center', weight='bold' if step == 4 else 'normal')
    for ax in (left, right):
        ax.xaxis.labelpad = 2
    save(fig, 'decoding')


if __name__ == '__main__':
    locality()
    tables()
    board_tables()
    savings()
    nor()
    decoding()
