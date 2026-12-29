// circuit.h - gate list reader (format: round_b_circuit_sim/tools/gen_circuits.py) and a
// deliberately simple fp64 reference simulator.
#ifndef CIRCUIT_H
#define CIRCUIT_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <complex.h>
#include "gate_kernels.h"
typedef struct {
    gate_t f;
    double complex d[4];
} circuit_gate_t; // f: for the fp32 kernels, d: for the fp64 reference

static circuit_gate_t *read_circuit(const char *path, int *n_out, int *ng_out) {
    FILE *f = fopen(path, "r");
    if (!f) {
        perror(path);
        exit(1);
    }
    int n = -1, ng = 0, cap = 1024, ln = 0;
    circuit_gate_t *gs = malloc(cap * sizeof *gs);
    char line[8192];
    while (fgets(line, sizeof line, f)) {
        ln++;
        char *tok[256];
        int nt = 0;
        for (char *p = strtok(line, " \t\r\n"); p && nt < 256; p = strtok(NULL, " \t\r\n"))
            tok[nt++] = p;
        if (!nt || tok[0][0] == '#') continue;
        if (!strcmp(tok[0], "QUBITS") && nt == 2) {
            n = atoi(tok[1]);
            continue;
        }
        if (n < 1 || nt < 2) {
            fprintf(stderr, "%s:%d: malformed line\n", path, ln);
            exit(1);
        }
        if (ng == cap) gs = realloc(gs, (cap *= 2) * sizeof *gs);
        circuit_gate_t *D = &gs[ng++];
        memset(D, 0, sizeof *D);
        gate_t *g = &D->f;
        double complex *d = D->d;
        const char *G = tok[0];
        snprintf(g->name, sizeof g->name, "%s", G);
        const int q0 = atoi(tok[1]), q1 = nt > 2 ? atoi(tok[2]) : 0;
        const double th = atof(tok[nt - 1]), c = cos(th / 2), s = sin(th / 2), r2 = sqrt(0.5);
#define MAT(a, b, e, h) (g->kind = G_MAT, d[0] = (a), d[1] = (b), d[2] = (e), d[3] = (h))
#define PHASE(x, m) (g->kind = G_DIAG, g->t = -1, g->cmask = (m), d[0] = cexp(I * (x)))
        g->t = q0;
        if (!strcmp(G, "H"))
            MAT(r2, r2, r2, -r2);
        else if (!strcmp(G, "X"))
            MAT(0, 1, 1, 0);
        else if (!strcmp(G, "RX"))
            MAT(c, -I * s, -I * s, c);
        else if (!strcmp(G, "RY"))
            MAT(c, -s, s, c);
        else if (!strcmp(G, "CX")) {
            MAT(0, 1, 1, 0);
            g->t = q1;
            g->cmask = 1ull << q0;
        } else if (!strcmp(G, "RZ")) {
            g->kind = G_DIAG;
            d[0] = cexp(-I * th / 2);
            d[1] = cexp(I * th / 2);
        } else if (!strcmp(G, "P"))
            PHASE(th, 1ull << q0);
        else if (!strcmp(G, "CZ"))
            PHASE(M_PI, (1ull << q0) | (1ull << q1));
        else if (!strcmp(G, "CP"))
            PHASE(th, (1ull << q0) | (1ull << q1));
        else if (!strcmp(G, "MCP")) {
            uint64_t m = 0;
            for (int x = 1; x < nt - 1; x++)
                m |= 1ull << atoi(tok[x]);
            PHASE(th, m);
        } else if (!strcmp(G, "SWAP")) {
            g->kind = G_SWAP;
            g->t2 = q1;
        } else {
            fprintf(stderr, "%s:%d: unknown gate %s\n", path, ln, G);
            exit(1);
        }
        for (int x = 0; x < 4; x++) {
            g->m[2 * x] = (float)creal(d[x]);
            g->m[2 * x + 1] = (float)cimag(d[x]);
        }
        if (g->t >= n || g->t2 >= n || g->cmask >> n) {
            fprintf(stderr, "%s:%d: qubit index out of range\n", path, ln);
            exit(1);
        }
    }
    fclose(f);
    *n_out = n;
    *ng_out = ng;
    return gs;
}

// Deliberately simple fp64 reference: visits every index and shares no code with gate_kernels.h.
static void apply_gate_ref(double complex *v, int n, const circuit_gate_t *D) {
    const gate_t *g = &D->f;
    const size_t N = (size_t)1 << n, c = g->cmask;
#pragma omp parallel for schedule(static)
    for (size_t i = 0; i < N; i++) {
        if ((i & c) != c) continue;
        if (g->kind == G_DIAG) {
            v[i] *= D->d[g->t >= 0 && (i >> g->t & 1)];
            continue;
        }
        if (g->kind == G_SWAP) {
            if ((i >> g->t & 1) && !(i >> g->t2 & 1)) {
                size_t j = i ^ ((size_t)1 << g->t) ^ ((size_t)1 << g->t2);
                double complex x = v[i];
                v[i] = v[j];
                v[j] = x;
            }
            continue;
        }
        if (i >> g->t & 1) continue;
        size_t j = i | (size_t)1 << g->t;
        double complex a = v[i], b = v[j];
        v[i] = D->d[0] * a + D->d[1] * b;
        v[j] = D->d[2] * a + D->d[3] * b;
    }
}
// Largest amplitude error; *relative is normalised by the largest amplitude.
static double max_error(const float *p, const double complex *v, int n, double *relative) {
    double e = 0, m = 0;
#pragma omp parallel for reduction(max : e, m) schedule(static)
    for (size_t i = 0; i < (size_t)1 << n; i++) {
        double x = hypot(p[2 * i] - creal(v[i]), p[2 * i + 1] - cimag(v[i])), y = cabs(v[i]);
        if (!(x <= e)) e = x;
        if (y > m) m = y;
    }
    *relative = e / m;
    return e;
}
#endif
