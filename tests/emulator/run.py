#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Run SDK sample images on a virtual 802.15.4 medium and check the air.

Images come from tests/sdk_apps (<app>-<name>.bin).  Every check looks at the
decrypted capture only, so it holds for any stack build.  Scenarios run in
parallel.

  run.py --emulator mcuemu --images DIR --out DIR --pair new:vendor --pair ...

A pair is <coordinator build>:<node build>.
"""
import argparse
import concurrent.futures as cf
import os
import pathlib
import subprocess
import sys

NODES = {"router": "sampleLight", "switch": "sampleSwitch", "contact": "sampleContactSensor"}
TC_LINK_KEY = "5a:69:67:42:65:65:41:6c:6c:69:61:6e:63:65:30:39"
FIELDS = ["frame.time_relative", "wpan.src16", "wpan.dst16", "wpan.cmd", "wpan.assoc.status",
          "zbee_nwk.src", "zbee_nwk.dst", "zbee_nwk.cmd.id", "zbee_aps.cmd.id",
          "zbee_aps.cluster", "zbee_aps.zdp_cluster", "_ws.col.info"]

MCU = """  - id: {id}
    mcus:
      - id: zb
        model: tlsr8258
        variant: F512
        firmware: {fw}
        start_at: {start}
        radio: {{air: air0, position: [{x}, 0, 1], tx_power_dbm: 10, protocols: [zigbee]}}
"""


def frames(pcap):
    cmd = ["tshark", "-r", str(pcap), "-o", "wpan.fcs_format:No FCS", "-o",
           'uat:zigbee_pc_keys:"%s","Normal","TC"' % TC_LINK_KEY, "-T", "fields", "-E", "separator=|"]
    for f in FIELDS:
        cmd += ["-e", f]
    out = subprocess.run(cmd, capture_output=True, text=True, timeout=60)
    if out.returncode and not out.stdout:
        raise RuntimeError(out.stderr.strip())
    return [dict(zip(FIELDS, line.split("|", len(FIELDS) - 1))) for line in out.stdout.splitlines()]


def num(value):
    try:
        return int(value.split(",")[0], 0)
    except ValueError:
        return None


def check(fr):
    """Milestones of an association join under centralized security."""
    node = None
    got = dict.fromkeys(["associated", "transport_key", "device_annce", "app_data"], False)
    for f in fr:
        if num(f["wpan.cmd"]) == 2 and num(f["wpan.assoc.status"]) == 0:
            got["associated"] = True
        if num(f["zbee_aps.cmd.id"]) == 5:
            got["transport_key"] = True
        if num(f["zbee_aps.zdp_cluster"]) == 0x0013:
            got["device_annce"] = True
            node = f["zbee_nwk.src"]
        elif node and f["zbee_nwk.src"] == node and num(f["zbee_nwk.dst"]) == 0 and (
                f["zbee_aps.zdp_cluster"] or f["zbee_aps.cluster"] or f["zbee_aps.cmd.id"]):
            got["app_data"] = True
    return got


def run(args, coord, build, role):
    d = args.out / ("%s-%s-%s" % (coord, build, role))
    d.mkdir(parents=True, exist_ok=True)
    img = args.images.resolve()
    (d / "s.yaml").write_text(
        "version: 1\nworld:\n  seed: %d\n  radio:\n    - {id: air0, model: log_distance, "
        "reference_loss_db: 40, path_loss_exponent: 2.5}\ndevices:\n" % args.seed
        + MCU.format(id="c", fw=img / ("sampleGW-%s.bin" % coord), start="0s", x=0)
        + MCU.format(id="n", fw=img / ("%s-%s.bin" % (NODES[role], build)), start="7s", x=4)
        + 'attach:\n  - {endpoint: air0, sink: "pcap:air.pcap"}\n')
    with open(d / "log", "w") as log:
        rc = subprocess.run([str(args.emulator), "sim", "s.yaml", "--for", args.time], cwd=d,
                            stdout=log, stderr=subprocess.STDOUT, timeout=args.timeout).returncode
    fr = frames(d / "air.pcap")
    with open(d / "air.txt", "w") as out:
        for f in fr:
            out.write("  ".join(f[k] or "-" for k in FIELDS) + "\n")
    return d.name, rc, len(fr), check(fr)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--emulator", type=pathlib.Path, required=True)
    p.add_argument("--images", type=pathlib.Path, required=True)
    p.add_argument("--out", type=pathlib.Path, required=True)
    p.add_argument("--pair", action="append", required=True)
    p.add_argument("--role", action="append", choices=NODES)
    p.add_argument("--time", default="25s")
    p.add_argument("--timeout", type=int, default=100)
    p.add_argument("--seed", type=int, default=1)
    args = p.parse_args()
    args.emulator = args.emulator.resolve()
    jobs = [(*pair.split(":"), role) for pair in args.pair for role in args.role or NODES]
    bad = 0
    with cf.ThreadPoolExecutor(max(1, (os.cpu_count() or 4) // 2)) as pool:
        futures = {pool.submit(run, args, *j): j for j in jobs}
        for fut in cf.as_completed(futures):
            try:
                name, rc, count, got = fut.result()
            except Exception as e:  # one broken scenario must not hide the others
                print("FAIL %s: %s" % ("-".join(futures[fut]), e))
                bad += 1
                continue
            missing = [k for k, v in got.items() if not v]
            ok = rc == 0 and not missing
            bad += not ok
            print("%s %-28s rc=%d frames=%d%s" % ("ok  " if ok else "FAIL", name, rc, count,
                                                 " missing: " + ", ".join(missing) if missing else ""))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
