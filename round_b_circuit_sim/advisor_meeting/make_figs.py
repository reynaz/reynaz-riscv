import csv, os, sys
import matplotlib; matplotlib.use("Agg")
import matplotlib.pyplot as plt
SRC = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "results", "2026-12-09", "summary_round_b.csv")
OUT = os.path.dirname(os.path.abspath(__file__))
rows = list(csv.DictReader(open(SRC)))
circs = ["qft", "random", "grover"]
cfgs = [(1,"spread"),(2,"close"),(2,"spread"),(4,"close"),(4,"spread"),(8,"spread")]
vars_ = ["B13","B14","R","B13R"]
lab = {"B13":"Blocking 64 KB (B13)","B14":"Blocking 128 KB (B14)","R":"Remap (R)","B13R":"B13 + Remap"}
col = {"B13":"#2a6fdb","B14":"#7fa8ec","R":"#e07b39","B13R":"#5a9e5a"}
def get(c,t,b,v,k):
    for r in rows:
        if r["devre"]==c and int(r["thread"])==t and r["binding"]==b and r["varyant"]==v: return float(r[k])
    return None
plt.rcParams.update({"font.size":10,"axes.spines.top":False,"axes.spines.right":False})
# 1) speedup bars
fig, axes = plt.subplots(1,3,figsize=(15,4.6),sharey=True)
w=0.2
for ax,c in zip(axes,circs):
    for i,v in enumerate(vars_):
        ys=[get(c,t,b,v,"hizlanma_base") for t,b in cfgs]
        xs=[j+(i-1.5)*w for j in range(len(cfgs))]
        bars=ax.bar(xs,ys,w,color=col[v],label=lab[v])
        if v=="B13":
            for x,y in zip(xs,ys): ax.text(x,y+0.01,f"{y:.2f}",ha="center",va="bottom",fontsize=7)
    ax.axhline(1.0,color="k",lw=0.8,ls="--")
    ax.set_xticks(range(len(cfgs))); ax.set_xticklabels([f"{t}t\n{b}" for t,b in cfgs])
    ax.set_title(f"{c.upper() if c=='qft' else c.capitalize()} (n=20, AoS)")
    ax.set_ylim(0.8,1.8)
axes[0].set_ylabel("Hızlanma (baseline'a göre, ×)")
axes[0].legend(loc="upper left",frameon=False,fontsize=8)
fig.suptitle("Tur B: varyantların baseline'a göre hızlanması (SpacemiT K1, medyan süre)",fontsize=11)
fig.tight_layout(); fig.savefig(os.path.join(OUT,"turB_hizlanma_bar.png"),dpi=200); fig.savefig(os.path.join(OUT,"turB_hizlanma_bar.pdf"))
# 2) thread scaling (spread binding), speedup vs 1t of same variant + ideal
fig, axes = plt.subplots(1,3,figsize=(15,4.4),sharey=True)
ts=[1,2,4,8]
for ax,c in zip(axes,circs):
    ax.plot(ts,ts,color="#999",ls=":",label="İdeal (doğrusal)")
    for v,st in [("base","k-o"),("B13","-s"),("B14","-^")]:
        t1=get(c,1,"spread",v,"medyan_ms")
        ys=[t1/get(c,t,"spread",v,"medyan_ms") for t in ts]
        ax.plot(ts,ys,st,color=("k" if v=="base" else col[v]),label=("Baseline" if v=="base" else lab[v]))
        ax.annotate(f"{ys[-1]:.1f}×",(8,ys[-1]),textcoords="offset points",xytext=(6,0),va="center",fontsize=8)
    ax.set_xticks(ts); ax.set_xlabel("Thread sayısı (spread)")
    ax.set_title(f"{c.upper() if c=='qft' else c.capitalize()} (n=20)")
axes[0].set_ylabel("Ölçekleme (aynı varyantın 1t süresine göre, ×)")
axes[0].legend(frameon=False,fontsize=8,loc="upper left")
fig.suptitle("Thread ölçeklemesi: baseline 8 thread'de bant genişliğine takılıyor, blocking takılmıyor",fontsize=11)
fig.tight_layout(); fig.savefig(os.path.join(OUT,"turB_thread_olcekleme.png"),dpi=200); fig.savefig(os.path.join(OUT,"turB_thread_olcekleme.pdf"))
# 3) table image + markdown
hdr=["Devre","Thread","Base (ms)","B13","B14","R","B13+R"]
tab=[]
for c in circs:
    for t,b in cfgs:
        r=[c.upper() if c=="qft" else c.capitalize(), f"{t}t {b}", f"{get(c,t,b,'base','medyan_ms'):.0f}"]
        for v in vars_: r.append(f"{get(c,t,b,v,'medyan_ms'):.0f} ms  ({get(c,t,b,v,'hizlanma_base'):.2f}×)")
        tab.append(r)
fig,ax=plt.subplots(figsize=(12,6.6)); ax.axis("off")
cells=[]; colors=[]
for r in tab:
    cc=["white"]*3
    for s in r[3:]:
        x=float(s.split("(")[1].rstrip("×)"))
        cc.append("#cfe3cf" if x>=1.15 else ("#eef6ee" if x>=1.03 else ("#f8d7cc" if x<0.97 else "white")))
    colors.append(cc)
t=ax.table(cellText=tab,colLabels=hdr,cellColours=colors,loc="center",cellLoc="center")
t.auto_set_font_size(False); t.set_fontsize(9); t.scale(1,1.35)
for j in range(len(hdr)): t[0,j].set_facecolor("#dde4ee"); t[0,j].set_text_props(weight="bold")
ax.set_title("Tur B, n=20, AoS: medyan süre ve baseline'a göre hızlanma (yeşil ≥1.15×, kırmızı <0.97×)",fontsize=10)
fig.tight_layout(); fig.savefig(os.path.join(OUT,"turB_tablo_n20.png"),dpi=200)
with open(os.path.join(OUT,"turB_tablo_n20.md"),"w") as f:
    f.write("| "+" | ".join(hdr)+" |\n|"+"---|"*len(hdr)+"\n")
    for r in tab: f.write("| "+" | ".join(r)+" |\n")
print("ok")
