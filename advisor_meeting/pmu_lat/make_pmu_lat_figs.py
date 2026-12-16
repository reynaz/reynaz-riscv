import csv, statistics as st, sys, os
import matplotlib; matplotlib.use("Agg")
import matplotlib.pyplot as plt
U="/mnt/user-data/uploads/reynaz-riscv"; A=U+"/round_a_diagnostics/results/2026-11-29/"
OUT=sys.argv[1]
C={24:"#257de0",20:"#f47230",15:"#00b894"}; MK={24:"o",20:"s",15:"^"}
TXT="#222222"; SEC="#6b6b6b"; GRID="#e6e6e6"
plt.rcParams.update({"font.size":10,"axes.edgecolor":SEC,"axes.labelcolor":TXT,"xtick.color":SEC,"ytick.color":SEC,
 "axes.spines.top":False,"axes.spines.right":False,"axes.grid":True,"grid.color":GRID,"grid.linewidth":0.8})
def load(p):
    rows=list(csv.DictReader(open(p))); d={}
    for r in rows: d.setdefault(int(r["qubit"]),[]).append(r)
    return {q:{k:st.median(float(r[k]) for r in v) for k in ("time_ms","cycles","l1d_rd_miss","instr","l1d_rd_acc","dtlb_rd_miss")} for q,v in d.items()}
S={24:load(U+"/round_0_characterization/results/2026-11-12/v4_hw_1t_081912.csv"),
   20:load(A+"v4_n20_hw_1t_205722.csv"),15:load(A+"v4_n15_hw_1t_205722.csv")}
rows=[]
for n,d in S.items():
    lines=(2**n)*8/64; pairs=2**(n-1); b=d[0]
    for q in sorted(d):
        r=d[q]
        # n=15: wall time too short, use cycles (1.8 GHz) for everything
        t = r["cycles"]/1.8e6 if n==15 else r["time_ms"]; t0 = b["cycles"]/1.8e6 if n==15 else b["time_ms"]
        slow=(t/t0-1)*100; mr=r["l1d_rd_miss"]/lines*100; dm=r["l1d_rd_miss"]-b["l1d_rd_miss"]
        cost=(t-t0)*1e6/dm if dm/lines>0.03 else None
        rows.append(dict(n=n,q=q,stride_B=8*2**q,time_ms=round(r["time_ms"],3),slowdown_pct=round(slow,1),
            l1_miss=int(r["l1d_rd_miss"]),l1_miss_ratio_pct=round(mr,1),extra_ns_per_miss=None if cost is None else round(cost,1),
            instr_per_pair=round(r["instr"]/pairs,2),dtlb_miss=int(r["dtlb_rd_miss"])))
with open(OUT+"/tablo1_qsweep_n24_n20_n15.csv","w",newline="") as f:
    w=csv.DictWriter(f,fieldnames=list(rows[0])); w.writeheader(); w.writerows(rows)
# ---- Fig 1
fig,ax=plt.subplots(1,3,figsize=(13,4.1))
for n in (24,20,15):
    R=[r for r in rows if r["n"]==n]; q=[r["q"] for r in R]
    lab={24:"n=24 (128 MiB, DRAM)",20:"n=20 (8 MiB, DRAM)",15:"n=15 (256 KiB, L2'de)"}[n]
    ax[0].plot(q,[r["slowdown_pct"] for r in R],color=C[n],marker=MK[n],ms=6,lw=2,label=lab,mec="white",mew=1)
    ax[1].plot(q,[r["l1_miss_ratio_pct"] for r in R],color=C[n],marker=MK[n],ms=6,lw=2,label=lab,mec="white",mew=1)
    Rc=[r for r in R if r["extra_ns_per_miss"] is not None]
    ax[2].plot([r["q"] for r in Rc],[r["extra_ns_per_miss"] for r in Rc],color=C[n],marker=MK[n],ms=6,lw=2,label=lab,mec="white",mew=1)
ax[0].set_title("(a) Yavaşlama (q=0'a göre)",loc="left",color=TXT); ax[0].set_ylabel("%")
ax[1].set_title("(b) L1D okuma miss / vektör satırı",loc="left",color=TXT); ax[1].set_ylabel("%")
ax[2].set_title("(c) Ek miss başına maliyet  c_q",loc="left",color=TXT); ax[2].set_ylabel("ns / ek miss")
for y,t in ((19,"L2 gecikmesi ≈19 ns"),(172,"DRAM ≈172 ns (page)")):
    ax[2].axhline(y,color=SEC,ls="--",lw=1); ax[2].text(-0.1,y+5,t,color=SEC,fontsize=8.5,ha="left")
for a in ax: a.set_xlabel("hedef qubit q  (stride = 8·2^q B)"); a.set_xticks(range(0,14,1)); a.set_xlim(-0.3,13.7)
ax[0].annotate("q7: +114 %",xy=(7,113.6),xytext=(9,100),color=TXT,fontsize=9,arrowprops=dict(arrowstyle="-",color=SEC))
ax[0].annotate("n=15 q7: +9 %",xy=(7,9.2),xytext=(9.3,30),color=TXT,fontsize=9,arrowprops=dict(arrowstyle="-",color=SEC))
ax[1].annotate("q7'de miss q6'dan AZ\nama süre 2×",xy=(7,36.7),xytext=(9,28),color=TXT,fontsize=9,arrowprops=dict(arrowstyle="-",color=SEC))
h,l=ax[0].get_legend_handles_labels(); fig.legend(h,l,frameon=False,fontsize=9.5,loc="lower center",ncol=3,bbox_to_anchor=(0.5,0.035))
fig.text(0.01,0.005,"Tek thread, çekirdek 0, medyan (n=24: 5, n=20: 20, n=15: 50 tekrar). n=15 için süre cycles/1.8 GHz'den. c_q=(t_q−t_0)/(miss_q−miss_0), yalnızca ek miss > vektör satırlarının %3'ü olan q'lar. "
 "Kaynak: v4_hw_1t_081912, v4_n20_hw_1t_205722, v4_n15_hw_1t_205722",fontsize=7.5,color=SEC)
fig.tight_layout(rect=(0,0.1,1,1)); fig.savefig(OUT+"/sekil1_yavaslama_miss_maliyet.png",dpi=200); plt.close(fig)
# ---- Fig 2 latency
def lat(p,cpu=None):
    R=[r for r in csv.DictReader(open(A+p)) if cpu is None or r["cpu"]==cpu]
    return [float(r["size_kb"]) for r in R],[float(r["ns_per_load"]) for r in R]
fig,ax=plt.subplots(1,2,figsize=(12,4.2),gridspec_kw={"width_ratios":[1.6,1]})
x,y=lat("lat_page_c0_205613.csv"); ax[0].plot(x,y,color=C[24],marker="o",ms=5,lw=2,mec="white",label="page modu (sayfa içi rastgele, TLB etkisi yok)")
x2,y2=lat("lat_full_c0_205641.csv"); ax[0].plot(x2,y2,color=C[20],marker="s",ms=5,lw=2,mec="white",label="full modu (tam rastgele, TLB miss dahil)")
ax[0].set_xscale("log",base=2); ax[0].set_xticks([4,32,256,512,4096,65536,262144]); ax[0].set_xticklabels(["4K","32K","256K","512K","4M","64M","256M"])
for xv,t in ((32,"L1D 32 KiB"),(512,"L2 512 KiB (cluster başına)")):
    ax[0].axvline(xv,color=SEC,ls=":",lw=1); ax[0].text(xv*1.08,240,t,color=SEC,fontsize=8.5)
for xv,yv,t in ((16,1.12,"1.1 ns (2 cycle)"),(192,18.9,"≈19 ns (34 cycle)"),(16384,176.5,"≈172–177 ns"),(65536,269,"208→269 ns")):
    ax[0].annotate(t,xy=(xv,yv),xytext=((xv*0.35 if xv>1000 else (60 if xv==192 else xv)),yv+(45 if xv==192 else 22)),fontsize=9,color=TXT,arrowprops=dict(arrowstyle="-",color=SEC))
ax[0].set_ylabel("ns / bağımlı yükleme"); ax[0].set_xlabel("çalışma kümesi"); ax[0].set_ylim(0,290)
ax[0].set_title("(a) Gecikme merdiveni (lat_chase, çekirdek 0)",loc="left",color=TXT); ax[0].legend(frameon=False,fontsize=8.5,loc="lower right",bbox_to_anchor=(1,0.12))
xa,ya=lat("lat2_ayni_0_1_205710.csv","0"); xf,yf=lat("lat2_farkli_0_4_205715.csv","0")
ax[1].plot(xa,ya,color=C[24],marker="o",ms=5,lw=2,mec="white",label="2 thread aynı cluster (0+1)")
ax[1].plot(xf,yf,color=C[20],marker="s",ms=5,lw=2,mec="white",label="2 thread farklı cluster (0+4)")
ax[1].set_xscale("log",base=2); ax[1].set_xticks([128,256,512,1024]); ax[1].set_xticklabels(["128K","256K","512K","1M"])
ax[1].set_xlabel("thread başına çalışma kümesi"); ax[1].set_ylabel("ns / yükleme (thread 0)"); ax[1].set_ylim(0,200)
ax[1].set_title("(b) Paylaşılan L2: 384 KiB'de 157 vs 38 ns",loc="left",color=TXT); ax[1].legend(frameon=False,fontsize=8.5,loc="upper left")
fig.text(0.01,0.005,"Kaynak: round_a_diagnostics/results/2026-11-29/lat_page_c0_205613, lat_full_c0_205641, lat2_ayni_0_1_205710, lat2_farkli_0_4_205715. Çekirdek 4 (lat_page_c4) çekirdek 0 ile aynı: 19 / 171 ns.",fontsize=7.5,color=SEC)
fig.tight_layout(rect=(0,0.03,1,1)); fig.savefig(OUT+"/sekil2_gecikme_merdiveni.png",dpi=200); plt.close(fig)
# ---- Table PMU
P={r["code"]:r for r in csv.DictReader(open(A+"pmu_tara_205329.csv"))}
def f(v):
    v=float(v); return f"{v/1e6:.2f} M" if v>=1e6 else (f"{v/1e3:.1f} k" if v>=1e4 else f"{int(v)}")
sel=[("ref_l1d_rd_miss","L1D read miss (Linux)","referans (ölçüm)"),("ref_dtlb_rd_miss","dTLB read miss (Linux)","referans (ölçüm)"),("ref_cycles","cycles","referans (ölçüm)"),
 ("0xa3","ham 0xa3","L2 demand miss? (ÇIKARIM)"),("0xb9","ham 0xb9","L2 miss / refill? (ÇIKARIM)"),("0xac","ham 0xac","L2 erişimi? (ÇIKARIM)"),
 ("0x67","ham 0x67","bellek stall? ≈1.9× cycle (ÇIKARIM)"),("0x6b","ham 0x6b","bellek stall? (ÇIKARIM)")]
cells=[[lab,f(P[c]["L1"]),f(P[c]["L2"]),f(P[c]["RAM"]),f(P[c]["SEQ"]),m] for c,lab,m in sel]
with open(OUT+"/tablo2_pmu_parmak_izi.csv","w",newline="") as fh:
    w=csv.writer(fh); w.writerow(["olay","L1 (16KiB chase)","L2 (256KiB chase)","DRAM (64MiB chase)","SEQ (64MiB sıralı)","anlam"])
    for c,lab,m in sel: w.writerow([lab,P[c]["L1"],P[c]["L2"],P[c]["RAM"],P[c]["SEQ"],m])
fig,ax=plt.subplots(figsize=(11,3.6)); ax.axis("off")
t=ax.table(cellText=cells,colLabels=["Olay","L1\n16 KiB chase","L2\n256 KiB chase","DRAM\n64 MiB chase","SEQ\n64 MiB sıralı","Anlam"],loc="center",cellLoc="right",colLoc="center",
 colWidths=[0.2,0.12,0.12,0.12,0.12,0.32])
t.auto_set_font_size(False); t.set_fontsize(9.5); t.scale(1,1.55)
for (r,c),cell in t.get_celld().items():
    cell.set_edgecolor(GRID)
    if r==0: cell.set_text_props(weight="bold",color=TXT); cell.set_facecolor("#f3f3f3")
    if c in (0,5) and r>0: cell._loc="left"; cell.set_text_props(ha="left")
    if r==4: cell.set_facecolor("#eaf2fc")
ax.set_title("Tablo: PMU ham olay parmak izi (her iş yükü 2^20 yükleme). 0xa3 beklenen L2-miss deseni ≈0 / ≈0 / ≈N / ≪N ile uyuşuyor\nama DRAM'de yükleme başına ≈1.9 sayıyor ve SEQ sayısı sayfa sayısına (16 384) eşit → doğrulanmadı.",fontsize=9.5,color=TXT,loc="left")
fig.text(0.01,0.02,"Kaynak: round_a_diagnostics/results/2026-11-29/pmu_tara_205329.csv. Linux'ta LLC olayı yok (ll_rd_miss = −1), DDR PMU kayıtlı değil. Olay anlamları üretici belgesi olmadan parmak izinden tahmin.",fontsize=7.5,color=SEC)
fig.savefig(OUT+"/tablo2_pmu_parmak_izi.png",dpi=200,bbox_inches="tight"); plt.close(fig)
for r in rows:
    if r["q"] in (0,5,6,7,8,9,10,12): print(r)
