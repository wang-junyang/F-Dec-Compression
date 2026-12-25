"""Figures 7 and 8."""
from pathlib import Path
import numpy as np
import matplotlib as mpl
import matplotlib.pyplot as plt

HERE = Path(__file__).resolve().parents[1] / 'build/figures'
TEAL, RUST, RED = '#31867F', '#B76438', '#B20000'
GRID = '#DADADA'
STYLE = {'font.family':'serif','font.serif':['Times New Roman','Liberation Serif','DejaVu Serif'],
         'font.size':7.7,'pdf.fonttype':42,'axes.linewidth':.5,'axes.spines.top':False,
         'axes.spines.right':False,'axes.spines.left':False,'axes.labelsize':8,
         'xtick.major.size':2,'xtick.major.width':.5,'ytick.major.size':0,
         'xtick.major.pad':2,'ytick.major.pad':3,'hatch.linewidth':.38,
         'legend.frameon':False,'text.color':'black','axes.labelcolor':'black',
         'xtick.color':'black','ytick.color':'black'}

def export(fig, name):
    fig.savefig(HERE/(name+'.pdf'), metadata={'CreationDate':None})

    plt.close(fig)

def guide(ax):
    ax.set_axisbelow(True)
    ax.grid(axis='y', color=GRID, lw=.38)

@mpl.rc_context(STYLE)
def savings(y, changes):
    fig = plt.figure(figsize=(3.4,1.23))
    left = fig.add_axes([.054,.236,.402,.612])
    right = fig.add_axes([.566,.236,.427,.612])
    for ax, title in [(left,'(a) Mean encoded size'), (right,'(b) Change in field cost')]:
        ax.set_title(title,size=8.3,weight='bold',pad=3)
        ax.tick_params(labelsize=7.15)
        guide(ax)
    left.set(xlim=(-.3,8.36),ylim=(19,25.3),yticks=[19,21,23,25])
    left.set_xticks(range(9),['0','1','2','4','8','16','32','64','∞'])
    left.set_xlabel('Reuse limit R',labelpad=1)
    left.plot(y,color='black',lw=.85,marker='o',ms=2.8,mfc='white',mec='black',mew=.65)
    for i, label, color, marker, dx, dy in [(3,'Default',RED,'o',-5,21),(5,'Minimum','black','D',0,7)]:
        left.plot(i,y[i],marker,color=color,ms=3.6,mew=.45)
        left.annotate(label+'\n'+format(y[i],'.2f'),(i,y[i]),xytext=(dx,dy),
                      textcoords='offset points',ha='center',va='bottom',weight='bold',size=7,
                      bbox=dict(fc='white',ec='none',pad=.45),color=color,linespacing=1.02,
                      arrowprops=dict(arrowstyle='-',color=color,lw=.5,shrinkA=.5))
        tick=left.get_xticklabels()[i]
        tick.set_weight('bold')
        tick.set_color(color)
    for i in [0,8]:
        left.annotate(format(y[i],'.2f'),(i,y[i]),xytext=(4,0) if not i else (2,4),
            textcoords='offset points',va='center' if not i else 'bottom',ha='left' if not i else 'right',
            bbox=dict(fc='white',ec='none',pad=.25),size=7)
    right.set(xlim=(-.53,2.53),ylim=(-4.2,1.95),yticks=[-4,-3,-2,-1,0,1])
    right.set_xticks([0,1,2],['Exponent','Payload','Width'])
    right.axhline(0,color='black',lw=.6,zorder=3)
    for values,shift,fc,ec,hatch,label in [
        (changes[0],-.195,'#ADD9D3',TEAL,'////','R = 0 → 4'),
        (changes[1],.195,'#F1BFA6',RUST,None,'R = 16 → ∞')]:
        pos=np.arange(3)+shift
        right.bar(pos,values,.33,facecolor=fc,edgecolor=ec,lw=.45,hatch=hatch,label=label)
        for j,(x,z) in enumerate(zip(pos,values)):
            dx = 2 if j==0 else (1.8 if j==2 and shift>0 else 0)
            dy = -1.5 if z<0 else 1.5
            if j==2 and shift<0: dy=-6
            right.annotate(format(z,'+.2f').replace('-','−'),(x,z),xytext=(dx,dy),
                bbox=dict(fc='white',ec='none',pad=.12),textcoords='offset points',
                va='top' if z<0 else 'bottom',ha='center',size=7)
    right.legend(loc='lower right',borderaxespad=.08,borderpad=.14,fontsize=7.1,handlelength=1.5,
                 handletextpad=.5,labelspacing=.24,frameon=True,facecolor='white',edgecolor='none',framealpha=1)
    export(fig,'savings')

@mpl.rc_context(STYLE)
def nor(series):
    fig=plt.figure(figsize=(3.4,1.53))
    ax=fig.add_axes([.137,.221,.838,.753])
    ax.set(xlim=(0,70),ylim=(-23,55),xticks=range(0,71,10),yticks=[-20,0,20,40])
    ax.set_xlabel('Encoded size (bits/value)',labelpad=1)
    ax.set_ylabel('Δ write time (µs/value)',labelpad=2)
    ax.hlines([-20,20,40],0,64,color=GRID,lw=.38,zorder=1)
    ax.axhspan(-23,0,color='#F1F1F1',lw=0,zorder=0)
    ax.axhline(0,xmax=64/70,color='black',lw=.6,zorder=1.6)
    ax.axvline(64,color='#555555',ls=(0,(3,2)),lw=.6)
    ax.text(67.3,12,'Raw size (64 bits)',rotation=90,ha='center',va='center',size=7.25)
    for (x,y),marker,fc,label in zip(series,['o','^'],['#ADD9D3','#F1BFA6'],['F-Dec','F-Dec-DO']):
        assert len(x)==len(y)==23
        ax.scatter(x,y,marker=marker,s=13 if marker=='o' else 18,facecolor=fc,
                   edgecolor='black',lw=.30,label=label,zorder=3)
    for y,label in [(-10,'Faster than raw'),(29,'Slower than raw')]:
        ax.text(62.4,y,label,ha='right',va='center',style='italic',size=7.7)
    ax.legend(loc='upper left',borderaxespad=0,ncol=2,columnspacing=1.25,
              handletextpad=.35,handlelength=1,fontsize=7.7,markerscale=1.18)
    export(fig,'nor')
