# Clean measurements

All final measurements for the paper, repeated from scratch with one common harness. The older folders of
this repository (`round_*`) are earlier exploration; their absolute times are not directly comparable.

| Folder | Contents |
|---|---|
| `scripts/` | the measurement harness: `run_benchmarks.sh`, C sources, analysis tools, summaries (`scripts/results/`) |
| `riscv_results/` | raw results exactly as copied from the board, one archive per run |

The harness itself (every file, build flags, verification of the access patterns) is described in
[`scripts/README.md`](scripts/README.md).

## Setup

- Board: Orange Pi RV2, SpacemiT K1, 8 in-order X60 cores at 1.8 GHz in 2 clusters, 32 KiB L1D per core,
  512 KiB L2 per cluster, RVV 1.0 with 256-bit vectors. Compiler: GCC 14.2, `-O3`, auto-vectorisation off.
- Kernel under test: the Rx gate on target qubit q, in a scalar and an RVV version. It reads two streams that
  are 8 · 2^q bytes apart: 1 KiB for q7, 2 KiB for q8, 4 KiB for q9.
- Each configuration runs 10 times as separate processes in shuffled order (pilots: once). Runs
  disturbed by other processes are repeated.
- Times are medians in ns per amplitude pair or ns per cache line. Lower is better.

## Measurements

| Measurement | Question | Mode of `run_benchmarks.sh` | Raw data | Summary in `scripts/results/` |
|---|---|---|---|---|
| Correctness | Do the kernels compute the right state? | `test` | `sonuc_test_2026-12-22_*` | |
| Alignment | Does the start address of the array matter? | no longer a separate mode | `sonuc_hizalama_2026-12-22_*` | |
| Stage 1 | Which target qubits are slow? | `stage1` | `sonuc_asama1_2026-12-23_*` | `2026-12-23/stage1_summary.csv` |
| Stage 2 | When does the L1D prefetcher stop? | `stage2` | `results_stage2_2026-12-26_*` | `2026-12-26/stage2_summary.csv` |
| Stage 2b | Does the rule carry over to other gates? Do prefetch instructions help? | `stage2b` | `results_stage2b_2026-12-26_*` | `2026-12-26/stage2b_summary.csv` |
| DRAM | Do slow qubits move more data? | `dram` | `results_dram_2026-12-26_*` | `2026-12-26/dram_summary.csv`, `triad_summary.csv` |
| Stage 2c | Why are q7 and q8 slow? | `stage2c` | not available yet | prediction: `2026-12-29/block_order_prediction.md` |

Archives with `pilot` or `deneme` in the name are short trial runs and are not used for results.

## Results so far

**Stage 1: q7, q8 and q9 are slow.** n = 24, 1 thread, ns per pair:

| Kernel | q12 | q7 | q8 | q9 | q9, array shifted by 4 KiB |
|---|---|---|---|---|---|
| scalar | 18.4 | 38.5 | 32.0 | 65.7 | 19.5 |
| RVV | 7.0 | 27.2 | 20.7 | 53.3 | 8.0 |

The shift removes the q9 slowdown and leaves q7 and q8 unchanged, so they have a different cause.

**Stage 2: the 8 KiB rule.** The L1D prefetcher stops when two interleaved streams lie in the same 8 KiB
region but in different 4 KiB pages. All 15 cases that fully match the rule are slow (at least 121 ns per
line); all 53 cases that do not match are faster (at most 81 ns). Among single-qubit gates, only q9 matches.
The rule concerns the access pattern, not quantum simulation; other programs have not been measured yet.

**Stage 2b: other gates and software prefetch.** The rule was used to predict 13 cases of multi-qubit gates
before measuring them. The direction was right in all 13, the size only for the gate on q9 and q12.
Software prefetch helps at q7 and q8 but not at q9.

**DRAM: slow qubits move no extra data.** Measured traffic is 1.00 to 1.04 times the expected reads and 0.99
to 1.01 times the expected writes for every qubit. The slowdown is waiting time, not additional traffic.

**Stage 2c: open.** The hypothesis is that at q7 and q8 a new block inside the same 8 KiB region disturbs the
prefetcher. It is not proven. The predictions were written before the measurement.

## Reproducing a measurement

On the board, one measurement at a time:

```bash
cd scripts
bash run_benchmarks.sh test                                # must print "CORRECTNESS OK"
nohup bash run_benchmarks.sh stage2 > stage2.log 2>&1 &    # or any other mode of the table
```

From an existing archive, for example stage 2, inside `clean_measurements/`:

```bash
mkdir -p /tmp/raw && tar xzf riscv_results/results_stage2_2026-12-26_180637.tgz -C /tmp/raw
python3 scripts/tools/summarize_stage2.py /tmp/raw/results_stage2_2026-12-26_180637 /tmp/stage2_summary.csv
```

The `dram` mode needs read access to `/dev/ddr_bw`. Never open that device by hand and never run two DRAM
measurements at once; the driver can crash the board.

## Note on the `sonuc_*` archives

The runs of 22 and 23 December were made with an earlier version of the harness that used Turkish file and
column names. The archives are kept unchanged. `summarize_stage1.py` expects the current names and
cannot read them; `stage1_summary.csv` was produced from them with the matching earlier tool.
