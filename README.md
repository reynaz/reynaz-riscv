# reynaz-riscv

Effect of memory access patterns and qubit placement on state-vector simulation speed
on an OrangePi RV2 (SpacemiT X60, 8 in-order cores, 2 clusters × 512 KB L2).

Each round has its own folder with `src/` (code), `scripts/` (measurement script run on
the board) and `results/<date>/` (outputs: `.csv` results, `.meta` system state, `.log` stderr).
Notes in Turkish refer to the rounds as "Tur 0/A/B/C".

| Folder | Contents | Dates |
|---|---|---|
| `common/` | Shared by all rounds: `run_exp.sh` (records each run with system state), `gate_sweep.c` (applies Rx to q = 0…n−1) | |
| `round_0_characterization/` | gate_sweep v2–v4 qubit sweep (1–8 threads, spread/close/unbound), STREAM bandwidth | Oct 28 – Nov 12 |
| `round_a_diagnostics/` | L1/L2/RAM latency (`lat_chase`), PMU discovery (`pmu_tara`), software prefetch (`zicbop_test`), gate_sweep with HW counters | Nov 29 |
| `round_b_circuit_sim/` | Circuit simulator (`circsim.c`): QFT, Grover, random circuits; baseline / cache blocking / qubit remapping / AoS–SoA. `tools/gen_circuits.py` (Qiskit, on the Mac), `circuits/` (gate lists + fp64 references) | Dec 9 – |
| `round_d_dram_bw/` | Real DRAM→CPU bandwidth via `/dev/ddr_bw` (SpacemiT ddraxi_mon): calibration, gate_sweep per qubit, STREAM check | Dec 10 – |
| `round_c_arch_sim/` | QEMU cache plugin and gem5 (AWS) models with/without prefetcher | Nov 24 – Dec 5 |

## Running on the board

All scripts run from the repository root and put compiled programs in `bin/` (not in git):

```
cd ~/reynaz-riscv
bash round_b_circuit_sim/scripts/run_round_b.sh test
```

Fetching results to the Mac (example, round B):

```
scp -r rDogan@<board>:~/reynaz-riscv/round_b_circuit_sim/results/<date> round_b_circuit_sim/results/
```

Note: result files of round B keep the `turB_` prefix so that all runs of the campaign share one naming scheme.
