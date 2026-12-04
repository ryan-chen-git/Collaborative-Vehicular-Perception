#!/usr/bin/env python3
"""
Analyze CVP hardware-validation serial logs from transmitter and receiver.

Matches packets by (sess, seq). Does NOT compute one-way latency from
unsynchronized device timestamps.

Usage:
  python3 analyze_hw_logs.py --tx tx.log --rx rx.log
  python3 analyze_hw_logs.py --tx tx.log --rx rx.log --json out.json
"""

from __future__ import annotations

import argparse
import json
import math
import re
import statistics
import sys
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, List, Optional, Tuple


KV_RE = re.compile(r"(\w+)=([^\s]+)")


def parse_cvp_line(line: str) -> Optional[dict]:
    line = line.strip()
    if "CVP " not in line and not line.startswith("CVP "):
        # Allow prefix noise from idf_monitor / timestamps
        idx = line.find("CVP ")
        if idx < 0:
            return None
        line = line[idx:]
    if not line.startswith("CVP "):
        return None
    fields = {"_raw": line}
    for k, v in KV_RE.findall(line):
        fields[k] = v
    return fields


def percentile(sorted_vals: List[float], p: float) -> float:
    if not sorted_vals:
        return float("nan")
    if len(sorted_vals) == 1:
        return float(sorted_vals[0])
    k = (len(sorted_vals) - 1) * (p / 100.0)
    f = math.floor(k)
    c = math.ceil(k)
    if f == c:
        return float(sorted_vals[int(k)])
    d0 = sorted_vals[f] * (c - k)
    d1 = sorted_vals[c] * (k - f)
    return float(d0 + d1)


def summarize(vals: List[float]) -> dict:
    if not vals:
        return {
            "count": 0,
            "avg": None,
            "median": None,
            "p95": None,
            "p99": None,
            "max": None,
        }
    s = sorted(vals)
    return {
        "count": len(s),
        "avg": statistics.fmean(s),
        "median": statistics.median(s),
        "p95": percentile(s, 95),
        "p99": percentile(s, 99),
        "max": s[-1],
    }


@dataclass
class Report:
    tx_sent: int = 0
    tx_reject: int = 0
    rx_auth_accept: int = 0
    rx_auth_reject: int = 0
    rx_traj: int = 0
    sign_us: List[float] = field(default_factory=list)
    verify_us: List[float] = field(default_factory=list)
    reject_reasons: Counter = field(default_factory=Counter)
    replay_rej_max: int = 0
    overflow_max: int = 0
    tx_keys: set = field(default_factory=set)
    rx_accept_keys: set = field(default_factory=set)
    modes: Counter = field(default_factory=Counter)


def load_lines(path: Path) -> List[dict]:
    out = []
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        rec = parse_cvp_line(line)
        if rec:
            out.append(rec)
    return out


def key_of(rec: dict) -> Optional[Tuple[str, str]]:
    if "sess" in rec and "seq" in rec:
        return (rec["sess"], rec["seq"])
    return None


def analyze(tx_path: Path, rx_path: Path) -> Report:
    report = Report()
    tx = load_lines(tx_path)
    rx = load_lines(rx_path)

    for rec in tx:
        if rec.get("event") != "TX_PKT":
            continue
        report.modes[rec.get("mode", "UNKNOWN")] += 1
        if rec.get("result") == "SENT":
            report.tx_sent += 1
            k = key_of(rec)
            if k:
                report.tx_keys.add(k)
            if "sign_us" in rec:
                try:
                    report.sign_us.append(float(rec["sign_us"]))
                except ValueError:
                    pass
        else:
            report.tx_reject += 1

    for rec in rx:
        if rec.get("event") == "AUTH":
            # Count verify latency only when crypto verify actually ran.
            if "verify_us" in rec and rec.get("reason") in ("none", "bad_signature"):
                try:
                    report.verify_us.append(float(rec["verify_us"]))
                except ValueError:
                    pass
            elif "verify_us" in rec and rec.get("result") == "ACCEPT":
                try:
                    report.verify_us.append(float(rec["verify_us"]))
                except ValueError:
                    pass
            if "replay_rej" in rec:
                try:
                    report.replay_rej_max = max(report.replay_rej_max, int(rec["replay_rej"]))
                except ValueError:
                    pass
            if "overflow" in rec:
                try:
                    report.overflow_max = max(report.overflow_max, int(rec["overflow"]))
                except ValueError:
                    pass
            if rec.get("result") == "ACCEPT":
                report.rx_auth_accept += 1
                k = key_of(rec)
                if k:
                    report.rx_accept_keys.add(k)
            else:
                report.rx_auth_reject += 1
                report.reject_reasons[rec.get("reason", "unknown")] += 1
        elif rec.get("event") == "TRAJ":
            report.rx_traj += 1

    return report


def format_report(r: Report) -> str:
    matched = r.tx_keys & r.rx_accept_keys
    loss_denom = len(r.tx_keys) if r.tx_keys else 0
    loss = None
    if loss_denom:
        loss = 1.0 - (len(matched) / loss_denom)

    auth_total = r.rx_auth_accept + r.rx_auth_reject
    accept_rate = (r.rx_auth_accept / auth_total) if auth_total else None
    reject_rate = (r.rx_auth_reject / auth_total) if auth_total else None

    sign = summarize(r.sign_us)
    verify = summarize([v for v in r.verify_us if v > 0] or r.verify_us)

    lines = [
        "=== CVP hardware log analysis ===",
        "(One-way latency is NOT computed — device clocks are unsynchronized.)",
        "",
        f"TX packets SENT:              {r.tx_sent}",
        f"TX packets REJECT (local):    {r.tx_reject}",
        f"Unique TX (sess,seq):         {len(r.tx_keys)}",
        f"RX AUTH ACCEPT:               {r.rx_auth_accept}",
        f"RX AUTH REJECT:               {r.rx_auth_reject}",
        f"RX TRAJ decoded:              {r.rx_traj}",
        f"Matched TX∩RX accept:         {len(matched)}",
        f"Packet loss rate (by key):    {loss if loss is not None else 'n/a'}",
        f"Auth accept rate:             {accept_rate if accept_rate is not None else 'n/a'}",
        f"Auth reject rate:             {reject_rate if reject_rate is not None else 'n/a'}",
        f"Replay reject counter (max):  {r.replay_rej_max}",
        f"RX queue overflow (max):      {r.overflow_max}",
        f"TX modes seen:                {dict(r.modes)}",
        f"Reject reasons:               {dict(r.reject_reasons)}",
        "",
        "Signing latency (µs):",
        f"  n={sign['count']} avg={sign['avg']} median={sign['median']} "
        f"p95={sign['p95']} p99={sign['p99']} max={sign['max']}",
        "Verification latency (µs):",
        f"  n={verify['count']} avg={verify['avg']} median={verify['median']} "
        f"p95={verify['p95']} p99={verify['p99']} max={verify['max']}",
    ]
    return "\n".join(lines)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--tx", required=True, type=Path, help="Transmitter serial log file")
    ap.add_argument("--rx", required=True, type=Path, help="Receiver serial log file")
    ap.add_argument("--json", type=Path, help="Optional JSON report output path")
    args = ap.parse_args()

    if not args.tx.is_file() or not args.rx.is_file():
        print("TX/RX log files must exist", file=sys.stderr)
        return 1

    report = analyze(args.tx, args.rx)
    print(format_report(report))

    if args.json:
        matched = report.tx_keys & report.rx_accept_keys
        loss_denom = len(report.tx_keys)
        payload = {
            "tx_sent": report.tx_sent,
            "tx_reject": report.tx_reject,
            "rx_auth_accept": report.rx_auth_accept,
            "rx_auth_reject": report.rx_auth_reject,
            "rx_traj": report.rx_traj,
            "unique_tx": len(report.tx_keys),
            "matched": len(matched),
            "packet_loss_rate": (1.0 - len(matched) / loss_denom) if loss_denom else None,
            "replay_rej_max": report.replay_rej_max,
            "overflow_max": report.overflow_max,
            "reject_reasons": dict(report.reject_reasons),
            "modes": dict(report.modes),
            "sign_us": summarize(report.sign_us),
            "verify_us": summarize([v for v in report.verify_us if v > 0] or report.verify_us),
            "note": "Do not interpret t_ms differences as one-way latency",
        }
        args.json.write_text(json.dumps(payload, indent=2), encoding="utf-8")
        print(f"\nWrote {args.json}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
