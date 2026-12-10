#!/usr/bin/env python3
"""gen_circuits.py - Tur B: devre kapi listeleri + dogru cevap (referans) uretici.

Mac'te calisir (Qiskit gerekir:  pip install qiskit numpy).
Kart Python/Qiskit kurmak zorunda kalmasin diye devreler burada duz metne cevrilir;
kartta C simulatoru (round_b_circuit_sim/src/circsim.c) bu metni okur.

Kapi listesi bicimi (her satir bir kapi, '#' yorum):
    QUBITS 20                 <- ilk satir: qubit sayisi
    H 3                       <- kapi adi, qubit(ler), varsa aci (radyan)
    RX 0 0.3
    CX 1 4                    <- kontrol, hedef
    CP 2 5 0.785398           <- kontrol, hedef, aci
    SWAP 0 19
    MCP 0 1 2 ... 19 3.141593 <- cok kontrollu faz: tum qubit'ler, son sayi aci
Qubit numaralamasi Qiskit ile ayni: qubit q, state vector indeksinin q. biti.

Referans (n <= --ref-max): Qiskit Statevector, fp64 complex, ham ikili dosya
(2^n * 16 byte, little-endian). C tarafi fp32 sonucunu bununla karsilastirir.

Kullanim (reynaz-riscv klasorunden):
    python3 round_b_circuit_sim/tools/gen_circuits.py                       # varsayilan: n=20,22,24 + test seti
    python3 round_b_circuit_sim/tools/gen_circuits.py --n 20 --grover-iter 5 --layers 10
"""
import argparse
import os
from collections import Counter

import numpy as np
from qiskit import QuantumCircuit, transpile
from qiskit.circuit.library import QFTGate
from qiskit.quantum_info import Statevector

BASIS = ["h", "x", "rx", "ry", "rz", "p", "cx", "cp", "cz", "swap"]
NAMES = {"h": "H", "x": "X", "rx": "RX", "ry": "RY", "rz": "RZ", "p": "P",
         "cx": "CX", "cp": "CP", "cz": "CZ", "swap": "SWAP", "mcphase": "MCP"}
DIAGONAL = {"RZ", "P", "CP", "CZ", "MCP"}   # cift gerektirmeyen kapilar


# ---------------- devreler ----------------
def qft(n, seed):
    """Rastgele urun durumu girdisi (her qubit'e RY) + QFT.
    Girdi |0..0> olsaydi CP'lerin cogu etkisiz kalir, dogruluk testi zayif olurdu."""
    rng = np.random.default_rng(seed)
    qc = QuantumCircuit(n, name="qft")
    for q in range(n):
        qc.ry(float(rng.uniform(0, np.pi)), q)
    qc.append(QFTGate(n), range(n))
    return transpile(qc, basis_gates=BASIS, optimization_level=0)


def grover(n, iters, seed):
    """Sabit sayida Grover iterasyonu (optimal ~ pi/4*sqrt(2^n) cok uzun, olcum icin
    iterasyon sayisi sabit tutulur; her iterasyon ayni kapilar). Isaretli durum rastgele.
    Oracle ve difuzor cok kontrollu faz (MCP, pi) ile: simulatorde tek gecis kosegen kapi."""
    rng = np.random.default_rng(seed)
    marked = int(rng.integers(0, 2 ** n))
    zeros = [q for q in range(n) if not (marked >> q) & 1]
    qc = QuantumCircuit(n, name="grover")
    qc.h(range(n))
    for _ in range(iters):
        # oracle: |marked> -> -|marked>
        for q in zeros: qc.x(q)
        qc.mcp(np.pi, list(range(n - 1)), n - 1)
        for q in zeros: qc.x(q)
        # difuzor: 2|s><s| - I (global faz -1 farkiyla)
        qc.h(range(n)); qc.x(range(n))
        qc.mcp(np.pi, list(range(n - 1)), n - 1)
        qc.x(range(n)); qc.h(range(n))
    return qc


def random_layered(n, layers, seed):
    """Katmanli rastgele devre: her katmanda her qubit'e rastgele RX/RY/RZ,
    sonra rastgele eslestirilmis qubit ciftlerine CX (komsu olmayan ciftler de var,
    yani uzak qubit'lere de hedef dusuyor)."""
    rng = np.random.default_rng(seed)
    qc = QuantumCircuit(n, name="random")
    for _ in range(layers):
        for q in range(n):
            g = rng.integers(0, 3)
            th = float(rng.uniform(0, 2 * np.pi))
            (qc.rx, qc.ry, qc.rz)[g](th, q)
        perm = rng.permutation(n)
        for a in range(0, n - 1, 2):
            qc.cx(int(perm[a]), int(perm[a + 1]))
    return qc


# ---------------- disa aktarma ----------------
def to_lines(qc):
    lines = [f"QUBITS {qc.num_qubits}"]
    for ins in qc.data:
        name = ins.operation.name
        if name == "barrier":
            continue
        if name not in NAMES:
            raise ValueError(f"desteklenmeyen kapi: {name}")
        qs = [qc.find_bit(q).index for q in ins.qubits]
        ps = [float(p) for p in ins.operation.params]
        lines.append(" ".join([NAMES[name]] + [str(q) for q in qs] + [f"{p:.17g}" for p in ps]))
    return lines


def stats(lines):
    ops = Counter(l.split()[0] for l in lines[1:])
    targets = Counter()          # cift gerektiren kapilarin hedef qubit'i
    for l in lines[1:]:
        t = l.split()
        if t[0] in DIAGONAL:
            continue
        if t[0] == "SWAP":
            targets[int(t[1])] += 1; targets[int(t[2])] += 1
        elif t[0] == "CX":
            targets[int(t[2])] += 1
        else:
            targets[int(t[1])] += 1
    return ops, targets


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--n", type=int, nargs="+", default=[20, 22, 24])
    ap.add_argument("--test-n", type=int, nargs="+", default=[4, 6, 8, 10, 12],
                    help="dogruluk testi icin kucuk n (referansla birlikte)")
    ap.add_argument("--ref-max", type=int, default=12)
    ap.add_argument("--grover-iter", type=int, default=5)
    ap.add_argument("--layers", type=int, default=10)
    ap.add_argument("--seed", type=int, default=2026)
    ap.add_argument("--out", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "circuits"),
                    help="varsayilan: round_b_circuit_sim/circuits")
    a = ap.parse_args()

    os.makedirs(os.path.join(a.out, "ref"), exist_ok=True)
    rows = []
    for n in sorted(set(a.n) | set(a.test_n)):
        for cname, build in (("qft", lambda: qft(n, a.seed + n)),
                             ("grover", lambda: grover(n, a.grover_iter, a.seed + n)),
                             ("random", lambda: random_layered(n, a.layers, a.seed + n))):
            qc = build()
            lines = to_lines(qc)
            path = os.path.join(a.out, f"{cname}_n{n}.txt")
            with open(path, "w") as f:
                f.write("\n".join(lines) + "\n")
            ops, targets = stats(lines)
            if n <= a.ref_max:
                qc0 = qc.copy(); qc0.global_phase = 0   # kapi listesi global fazi tasimaz
                sv = np.asarray(Statevector(qc0).data, dtype=np.complex128)
                sv.tofile(os.path.join(a.out, "ref", f"{cname}_n{n}.ref"))
            hist = "|".join(str(targets.get(q, 0)) for q in range(n))
            rows.append(f"{cname},{n},{len(lines)-1},"
                        + ";".join(f"{k}:{v}" for k, v in sorted(ops.items()))
                        + f",{hist}")
            print(f"{path}: {len(lines)-1} kapi  {dict(ops)}")
    with open(os.path.join(a.out, "summary.csv"), "w") as f:
        f.write("devre,n,kapi_sayisi,kapi_turleri,hedef_histogrami(q0|q1|...)\n")
        f.write("\n".join(rows) + "\n")


if __name__ == "__main__":
    main()
