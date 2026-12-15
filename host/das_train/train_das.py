#!/usr/bin/env python3
"""LAST SIGNAL — offline training of the Driver Advisory System (DAS) MLP.

numpy only (Python 3.8+). Host-only, offline. Steps:
  1. Generate random SIMULATED approach episodes with the same physics as
     target/plant/plant_model.c (mass, notch-4 traction/power limit, Davis
     resistance, gradient, service brake) and the same supervised permitted
     speed as target/common/supervision.c (P curve, ls_train_defaults()).
  2. Solve each episode with dynamic programming over (distance, speed):
     minimise traction energy (kWh) + LAMBDA * travel time (s), subject to
     never exceeding the permitted speed and stopping at the target.
     The optimal action at each state (power / coast / brake) is the label.
  3. Train a 6-24-24-3 MLP (ReLU, softmax, Adam) on states from training
     episodes; report accuracy on HELD-OUT episodes (split by episode).
  4. Export weights to target/das/das_weights.h and a held-out CSV for the C
     inference test (target/das/test_das.c).

Everything here is a model of a SIMULATED train; the accuracy is imitation
accuracy against the DP policy, not a field energy saving.

usage: train_das.py [--episodes 80] [--seed 7] [--epochs 30] [--out-dir ../../target/das]
"""
import argparse
import json
import math
import os
import sys
import time

import numpy as np

# ---- plant physics (mirror of lsp_train_default in plant_model.c) -------------
MASS = 400000.0
ROT = 1.06
F_MAX = 300000.0
P_MAX = 5.0e6
DAVIS = (6000.0, 100.0, 8.0)
A_SERVICE_MAX = 0.8
G = 9.81
A_BRAKE_ADVICE = A_SERVICE_MAX * 2.0 / 3.0   # advised braking = driver service level 2

# ---- onboard train data (mirror of ls_train_defaults in supervision.c) ---------
TR = dict(a_eb=900, a_acc=500, t_detect=150, t_traction=1000, t_be=1500, t_bs=1500,
          t_warning=2000, t_driver=2000, dv_warning=1111, dv_sbi=1528, dv_ebi=2083,
          v_max=44444)
OVERLAP_MM = 50000
LINE_SPEED = 44444            # mm/s
V_REF = 44.444
D_REF = 3000.0
LAMBDA_KWH_PER_S = 0.15       # value of time (fixed; documented)
STOP_MARGIN_M = 30.0          # advisory aims to stop this far before the EoA

DX = 10.0                     # m
V_GRID = np.arange(0.0, 46.0 + 1e-9, 0.25)   # m/s
BIG = 1e9


def ceil_div(a, b):
    return -(-a // b)


def trigger_dist_p(v_mm_s, ve_mm_s):
    """ls_sup_trigger_dist(kind=LS_CURVE_P) in integer mm, vectorised over v."""
    v = np.maximum(v_mm_s.astype(np.int64), 0)
    ve = max(int(ve_mm_s), 0)
    t1 = TR["t_detect"] + TR["t_traction"]
    acc = TR["a_acc"]
    d = ceil_div(v * t1, 1000) + ceil_div(acc * t1 * t1, 2000000)
    v_bec = v + ceil_div(acc * t1, 1000)
    d = d + ceil_div(v_bec * TR["t_be"], 1000)
    d = d + np.where(v_bec > ve, ceil_div(v_bec * v_bec - ve * ve, 2 * TR["a_eb"]), 0)
    d = d + ceil_div(v * TR["t_bs"], 1000) + ceil_div(v * TR["t_warning"], 1000) \
        + ceil_div(v * TR["t_driver"], 1000)
    return d


_VS = np.arange(0, 200001, 50, dtype=np.int64)       # mm/s search grid (50 mm/s resolution)
_D_STOP = trigger_dist_p(_VS, 0)


def speed_at_p(d_mm, ve_mm_s=0, table=None):
    """Largest v (mm/s) with D_P(v) <= d (vectorised over d)."""
    tab = _D_STOP if table is None else table
    idx = np.searchsorted(tab, np.asarray(d_mm), side="right") - 1
    return np.where(idx < 0, 0, _VS[np.clip(idx, 0, len(_VS) - 1)])


def permitted_mm_s(x_m, target_m, restr):
    """Supervised permitted speed (P) at front positions x_m (array, metres).
    restr: list of (start_m, end_m, v_mm_s). Mirrors ls_sup_curves for P."""
    x_mm = (x_m * 1000.0).astype(np.int64)
    ceil_v = np.full(x_mm.shape, min(LINE_SPEED, TR["v_max"]), dtype=np.int64)
    for (s, e, vr) in restr:
        inside = (x_mm >= int(s * 1000)) & (x_mm < int(e * 1000))
        ceil_v = np.where(inside, np.minimum(ceil_v, vr), ceil_v)
    svl_mm = int(target_m * 1000) + OVERLAP_MM
    vp = np.minimum(ceil_v, speed_at_p(svl_mm - x_mm))
    for (s, e, vr) in restr:
        s_mm = int(s * 1000)
        ve = vr + TR["dv_ebi"]
        table = trigger_dist_p(_VS, ve)
        ahead = (s_mm > x_mm) & (s_mm < svl_mm)
        v_r = np.maximum(speed_at_p(s_mm - x_mm, ve, table), vr)
        vp = np.where(ahead, np.minimum(vp, v_r), vp)
    return vp


def static_limit(x_m, restr):
    lim = np.full(np.shape(x_m), LINE_SPEED, dtype=np.int64)
    for (s, e, vr) in restr:
        lim = np.where((x_m >= s) & (x_m < e), np.minimum(lim, vr), lim)
    return lim


def accel(v, action, grad_permille):
    """Plant-model acceleration (m/s^2) for action 0 power (notch 4), 1 coast, 2 brake."""
    r = np.where(v > 0, DAVIS[0] + DAVIS[1] * v + DAVIS[2] * v * v, 0.0)
    f_grade = MASS * G * grad_permille / 1000.0
    f = np.minimum(F_MAX, P_MAX / np.maximum(v, 0.5)) if action == 0 else np.zeros_like(v)
    a = (f - r - f_grade) / (MASS * ROT)
    if action == 2:
        a = a - A_BRAKE_ADVICE
    return a, f


def features(v_mps, d_m, vlim_mm_s, grad, vp_mm_s):
    """Must match das_features_from() in target/das/das_mlp.c."""
    v = np.asarray(v_mps, dtype=np.float64)
    d = np.clip(np.asarray(d_m, dtype=np.float64), 0, D_REF)
    vl = np.asarray(vlim_mm_s, dtype=np.float64) / 1000.0
    vp = np.asarray(vp_mm_s, dtype=np.float64) / 1000.0
    g = np.broadcast_to(np.asarray(grad, dtype=np.float64), v.shape)
    return np.stack([v / V_REF, d / D_REF, vl / V_REF, g / 10.0, vp / V_REF, (vp - v) / V_REF], axis=-1)


def solve_episode(rng):
    """Random episode -> (features, labels) for all finite-cost states."""
    length = float(rng.uniform(1200.0, 4500.0))        # distance to the stop target (m)
    grad = int(rng.choice([-6, -4, -2, 0, 0, 2, 4, 6]))
    restr = []
    if rng.random() < 0.4:
        s = float(rng.uniform(200.0, max(300.0, length - 600.0)))
        restr.append((s, s + float(rng.uniform(200.0, 600.0)), 22222))
    n = int(length / DX)
    xs = np.arange(n + 1) * DX
    eoa = length + STOP_MARGIN_M
    vp = permitted_mm_s(xs, eoa, restr) / 1000.0             # m/s cap at each x (EoA-based)
    vlim = static_limit(xs, restr)
    nv = len(V_GRID)
    V = np.where(V_GRID <= 0.5, 0.0, BIG)                     # terminal: stopped at the target
    pol = np.zeros((n, nv), dtype=np.int8)
    cost_to_go = np.zeros((n, nv))
    for i in range(n - 1, -1, -1):
        best = np.full(nv, BIG)
        best_a = np.zeros(nv, dtype=np.int8)
        for a in (0, 1, 2):
            acc, f = accel(V_GRID, a, grad)
            v2 = V_GRID ** 2 + 2.0 * acc * DX
            vn = np.sqrt(np.maximum(v2, 0.0))
            stalled = (v2 <= 0.0) & (i < n - 1)
            dt = DX / np.maximum(0.5 * (V_GRID + vn), 0.5)
            e_kwh = f * DX / 3.6e6
            c = e_kwh + LAMBDA_KWH_PER_S * dt + np.interp(vn, V_GRID, V)
            infeasible = stalled | (vn > vp[i + 1] + 1e-9) | (V_GRID > vp[i] + 0.25)
            c = np.where(infeasible, BIG, c)
            better = c < best - 1e-12
            best = np.where(better, c, best)
            best_a = np.where(better, a, best_a)
        V = np.minimum(best, BIG)
        pol[i] = best_a
        cost_to_go[i] = V
    ii, jj = np.nonzero(cost_to_go < BIG / 10)
    keep = V_GRID[jj] > 0.5
    ii, jj = ii[keep], jj[keep]
    vpm = permitted_mm_s(xs[ii], eoa, restr)
    # The DP stops at `length`; the EoA the train sees is STOP_MARGIN_M further on.
    X = features(V_GRID[jj], length + STOP_MARGIN_M - xs[ii], vlim[ii], grad, vpm)
    y = pol[ii, jj].astype(np.int64)
    return X, y, dict(length_m=round(length, 1), grad=grad, restr=len(restr))


# ---- MLP ----------------------------------------------------------------------
def init(rng, sizes):
    params = []
    for a, b in zip(sizes[:-1], sizes[1:]):
        params.append([rng.normal(0, math.sqrt(2.0 / a), (b, a)), np.zeros(b)])
    return params


def forward(params, X):
    hs = [X]
    h = X
    for k, (W, b) in enumerate(params):
        z = h @ W.T + b
        h = np.maximum(z, 0) if k < len(params) - 1 else z
        hs.append(h)
    z = hs[-1]
    z = z - z.max(axis=1, keepdims=True)
    p = np.exp(z)
    p /= p.sum(axis=1, keepdims=True)
    return hs, p


def train(params, X, y, rng, epochs, lr=2e-3, batch=256, class_w=None):
    m = [[np.zeros_like(W), np.zeros_like(b)] for W, b in params]
    v = [[np.zeros_like(W), np.zeros_like(b)] for W, b in params]
    t = 0
    for ep in range(epochs):
        order = rng.permutation(len(X))
        for s in range(0, len(X), batch):
            idx = order[s:s + batch]
            hs, p = forward(params, X[idx])
            g = p.copy()
            g[np.arange(len(idx)), y[idx]] -= 1.0
            if class_w is not None:
                g *= class_w[y[idx]][:, None]
            g /= len(idx)
            t += 1
            for k in range(len(params) - 1, -1, -1):
                W, b = params[k]
                gW = g.T @ hs[k]
                gb = g.sum(axis=0)
                if k > 0:
                    g = (g @ W) * (hs[k] > 0)
                for j, gr in enumerate((gW, gb)):
                    m[k][j] = 0.9 * m[k][j] + 0.1 * gr
                    v[k][j] = 0.999 * v[k][j] + 0.001 * gr * gr
                    mh = m[k][j] / (1 - 0.9 ** t)
                    vh = v[k][j] / (1 - 0.999 ** t)
                    params[k][j] -= lr * mh / (np.sqrt(vh) + 1e-8)
    return params


def c_array(name, a):
    flat = ", ".join("%.8ef" % x for x in np.asarray(a, dtype=np.float64).ravel())
    return "static const float %s[%d] = { %s };\n" % (name, a.size, flat)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--episodes", type=int, default=80)
    ap.add_argument("--heldout", type=int, default=20)
    ap.add_argument("--seed", type=int, default=7)
    ap.add_argument("--epochs", type=int, default=30)
    ap.add_argument("--per-episode", type=int, default=3000)
    here = os.path.dirname(os.path.abspath(__file__))
    ap.add_argument("--out-dir", default=os.path.join(here, "..", "..", "target", "das"))
    args = ap.parse_args()
    rng = np.random.default_rng(args.seed)
    t0 = time.time()

    def gen(n):
        Xs, ys, meta = [], [], []
        for _ in range(n):
            X, y, info = solve_episode(rng)
            if len(X) > args.per_episode:
                sel = rng.choice(len(X), args.per_episode, replace=False)
                X, y = X[sel], y[sel]
            Xs.append(X); ys.append(y); meta.append(info)
        return np.concatenate(Xs), np.concatenate(ys), meta

    Xtr, ytr, mtr = gen(args.episodes)
    Xte, yte, mte = gen(args.heldout)
    t_dp = time.time() - t0
    mu = Xtr.mean(axis=0)
    sigma = Xtr.std(axis=0) + 1e-6
    counts = np.bincount(ytr, minlength=3)
    class_w = (len(ytr) / (3.0 * np.maximum(counts, 1))) ** 0.5
    params = init(rng, [6, 24, 24, 3])
    params = train(params, (Xtr - mu) / sigma, ytr, rng, args.epochs, class_w=class_w)
    _, ptr = forward(params, (Xtr - mu) / sigma)
    _, pte = forward(params, (Xte - mu) / sigma)
    acc_tr = float((ptr.argmax(1) == ytr).mean())
    acc_te = float((pte.argmax(1) == yte).mean())
    per_class = {}
    conf = np.zeros((3, 3), dtype=int)
    for a, b in zip(yte, pte.argmax(1)):
        conf[a, b] += 1
    for k, name in enumerate(["power", "coast", "brake"]):
        n = conf[k].sum()
        per_class[name] = {"n": int(n), "recall": float(conf[k, k] / n) if n else None}
    majority = float((yte == np.bincount(ytr).argmax()).mean())
    report = {
        "where": "host Linux (offline training; SIMULATED physics; DP-optimal labels)",
        "episodes_train": args.episodes, "episodes_heldout": args.heldout, "seed": args.seed,
        "samples_train": int(len(ytr)), "samples_heldout": int(len(yte)),
        "label_counts_train": {"power": int(counts[0]), "coast": int(counts[1]), "brake": int(counts[2])},
        "train_accuracy": round(acc_tr, 4), "heldout_accuracy": round(acc_te, 4),
        "heldout_majority_baseline": round(majority, 4),
        "heldout_per_class": per_class, "heldout_confusion_rows_true_cols_pred": conf.tolist(),
        "lambda_kwh_per_s": LAMBDA_KWH_PER_S, "stop_margin_m": STOP_MARGIN_M, "dx_m": DX, "epochs": args.epochs,
        "dp_seconds": round(t_dp, 1), "total_seconds": round(time.time() - t0, 1),
        "model": "das-mlp-v1 6-24-24-3 relu/softmax",
    }
    os.makedirs(args.out_dir, exist_ok=True)
    name = "das-mlp-v1 (6-24-24-3, heldout acc %.1f%%, seed %d)" % (100 * acc_te, args.seed)
    with open(os.path.join(args.out_dir, "das_weights.h"), "w") as f:
        f.write("/* GENERATED by host/das_train/train_das.py — do not edit.\n"
                " * Imitation of a DP energy-optimal policy on the SIMULATED plant.\n"
                " * %s */\n" % json.dumps({k: report[k] for k in ("seed", "heldout_accuracy", "train_accuracy",
                                                                    "samples_train", "samples_heldout")}))
        f.write("#ifndef DAS_WEIGHTS_H\n#define DAS_WEIGHTS_H\n#define DAS_HAVE_WEIGHTS 1\n")
        f.write("#define DAS_H1 24\n#define DAS_H2 24\n")
        f.write('#define DAS_MODEL_NAME "%s"\n' % name)
        f.write(c_array("DAS_MU", mu) + c_array("DAS_SIGMA", sigma))
        for k, (W, b) in enumerate(params, 1):
            f.write(c_array("DAS_W%d" % k, W) + c_array("DAS_B%d" % k, b))
        f.write("#endif\n")
    with open(os.path.join(here, "heldout.csv"), "w") as f:
        f.write("# x0..x5 (raw features), label, numpy p0, p1, p2 — first 2000 held-out samples\n")
        for i in range(min(2000, len(yte))):
            f.write(",".join("%.9g" % x for x in Xte[i]) + ",%d," % yte[i]
                    + ",".join("%.7g" % x for x in pte[i]) + "\n")
    with open(os.path.join(here, "report.json"), "w") as f:
        json.dump(report, f, indent=2)
    print(json.dumps(report, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
