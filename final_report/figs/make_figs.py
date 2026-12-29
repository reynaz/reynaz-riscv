import csv, matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
O="/mnt/project-files/final_rapor/figs/"
plt.rcParams.update({"font.size":8,"axes.spines.top":False,"axes.spines.right":False,"savefig.bbox":"tight","savefig.pad_inches":0.02})
C={"a":"#2a6fdb","b":"#e8692c","c":"#1aa37a","d":"#666666","e":"#9b59b6"}
# Fig 1: q sweep
rows=list(csv.DictReader(open("/mnt/project-files/advisor_meeting/pmu_lat/tablo1_qsweep_n24_n20_n15.csv")))
fig,ax=plt.subplots(1,2,figsize=(7.0,2.2))
for n,col,mk,lab in [("24",C["a"],"o","n=24 (128 MiB, DRAM)"),("20",C["b"],"s","n=20 (8 MiB, DRAM)"),("15",C["c"],"^","n=15 (256 KiB, L2-resident)")]:
    r=[x for x in rows if x["n"]==n and int(x["q"])<=13]
    q=[int(x["q"]) for x in r]; s=[float(x["slowdown_pct"]) for x in r]
    ax[0].plot(q,s,marker=mk,ms=3,color=col,label=lab,lw=1.2)
    rr=[x for x in r if x["extra_ns_per_miss"]]
    ax[1].plot([int(x["q"]) for x in rr],[float(x["extra_ns_per_miss"]) for x in rr],marker=mk,ms=3,color=col,lw=1.2)
ax[0].set_xlabel("target qubit $q$ (partner distance $8\\cdot2^q$ B)"); ax[0].set_ylabel("slowdown vs. $q=0$ (%)")
ax[0].set_title("(a) gate time",fontsize=8); ax[0].legend(frameon=False,fontsize=6.5)
ax[1].axhline(172,ls="--",color=C["d"],lw=0.8); ax[1].text(0.2,178,"DRAM latency 172 ns",fontsize=6.5,color=C["d"])
ax[1].axhline(19,ls="--",color=C["d"],lw=0.8); ax[1].text(0.2,25,"L2 latency 19 ns",fontsize=6.5,color=C["d"])
ax[1].set_xlim(-0.5,13.5); ax[1].set_xlabel("target qubit $q$"); ax[1].set_ylabel("ns per extra L1 miss")
ax[1].set_title("(b) extra cost per L1 miss $c_q$",fontsize=8)
for a in ax: a.set_xticks(range(0,14)); a.grid(alpha=0.25,lw=0.5)
fig.savefig(O+"fig_qsweep.pdf")
# Fig 2: stride
S=[64,128,192,256,320,384,512,768,1024,1536,2048,3072,4096,8192,16384]
ns=[15.401,17.490,18.263,19.251,18.809,20.560,21.213,22.259,24.067,25.685,43.387,197.286,208.223,214.929,231.631]
fig,ax=plt.subplots(figsize=(3.4,2.0))
cols=[C["a"] if s<=1536 else (C["b"] if s==2048 else C["d"]) for s in S]
ax.bar(range(len(S)),ns,color=cols)
ax.axhline(172,ls="--",color="k",lw=0.7); ax.text(0,180,"DRAM latency",fontsize=6.5)
ax.set_xticks(range(len(S))); ax.set_xticklabels([str(s) if s<1024 else f"{s//1024}K" if s%1024==0 else "1.5K" for s in S],rotation=60,fontsize=6.5)
ax.set_xlabel("stride (bytes)"); ax.set_ylabel("ns per cache line"); ax.grid(axis="y",alpha=0.25,lw=0.5)
fig.savefig(O+"fig_stride.pdf")
# Fig 3: blocking modes G=4
qs=[5,6,7,8,9]
d={"base":[9.0,11.6,112,77,7.1],"blk":[8.2,9.5,33,23,2.5],"swpf":[16.2,22.1,85,15,14.1],"blk+pre-touch$^*$":[9,10,9,7,1.2]}
fig,ax=plt.subplots(figsize=(3.4,2.0)); w=0.2
for i,(k,v) in enumerate(d.items()):
    ax.bar([x+(i-1.5)*w for x in range(len(qs))],v,w,label=k,color=[C["d"],C["a"],C["b"],C["c"]][i])
ax.set_xticks(range(len(qs))); ax.set_xticklabels([f"q={q}" for q in qs]); ax.set_ylabel("slowdown vs. $q=0$ (%)")
ax.legend(frameon=False,fontsize=6.5,ncol=2,loc="upper left"); ax.grid(axis="y",alpha=0.25,lw=0.5)
fig.savefig(O+"fig_blocking.pdf")
# Fig 4: scaling
T=[1,2,4,8]
data={"QFT":([2440,1167,679,483],[2065,1043,533,302]),"Random":([3530,1833,1051,904],[3008,1542,829,536]),"Grover":([8022,3802,2068,1902],[7073,3542,1830,1274])}
fig,ax=plt.subplots(1,3,figsize=(7.0,2.0),sharey=True)
for a,(k,(b,bl)) in zip(ax,data.items()):
    a.plot(T,T,ls=":",color=C["d"],label="ideal")
    a.plot(T,[b[0]/x for x in b],marker="o",ms=3,color="k",label="baseline")
    a.plot(T,[bl[0]/x for x in bl],marker="s",ms=3,color=C["a"],label="blocking (B13)")
    a.text(8.15,b[0]/b[3],f"{b[0]/b[3]:.1f}x",fontsize=6.5,va="center"); a.text(8.15,bl[0]/bl[3],f"{bl[0]/bl[3]:.1f}x",fontsize=6.5,va="center",color=C["a"])
    a.set_title(f"{k} ($n=20$)",fontsize=8); a.set_xticks(T); a.set_xlabel("threads (spread)"); a.grid(alpha=0.25,lw=0.5)
ax[0].set_ylabel("speedup vs. own 1-thread time"); ax[0].legend(frameon=False,fontsize=6.5)
fig.savefig(O+"fig_scaling.pdf")
# Fig 5: gem5 vs board
qq=[4,5,6,7,8]
g={"board (X60)":[1.3,8.8,11.5,112.0,77.1],"gem5 none:none":[2.0,2.0,2.0,2.4,2.1],"gem5 none:stride":[66.0,3.4,4.7,2.2,1.5],"gem5 stride:none":[79.7,7.0,6.7,2.9,0.0],"gem5 AMPM:none":[1.9,1.7,0.0,14.0,3.3]}
fig,ax=plt.subplots(figsize=(3.4,2.0)); w=0.16
for i,(k,v) in enumerate(g.items()):
    ax.bar([x+(i-2)*w for x in range(len(qq))],v,w,label=k,color=["k",C["d"],C["a"],C["b"],C["c"]][i])
ax.set_xticks(range(len(qq))); ax.set_xticklabels([f"q={q}" for q in qq]); ax.set_ylabel("slowdown vs. $q=0$ (%)")
ax.legend(frameon=False,fontsize=6); ax.grid(axis="y",alpha=0.25,lw=0.5)
fig.savefig(O+"fig_gem5.pdf")
print("ok")
