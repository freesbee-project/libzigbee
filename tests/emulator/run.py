#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Run SDK sample images on a virtual 802.15.4 medium and check the air.

Images come from tests/sdk_apps (<app>-<name>.bin).  Every check looks at the
decrypted capture only, so it holds for any stack build.  Scenarios run in
parallel.

  run.py --emulator mcuemu --images DIR --out DIR --pair new:vendor --pair ...

A pair is <coordinator build>:<node build>. A node build whose name ends in
-probe (tests/sdk_apps, PROBE=1) must also answer a request to itself, rejoin, leave
with rejoin and come back, leave, and join again. A node that associates more often than its scenario needs fails.

--chain <coordinator>:<router>:<node> puts the router between two nodes that do not
hear each other. The node must join through it and talk to the coordinator.

--start moves the start of the node and may be repeated: the seed of the
emulator does not change a run, the moment of the start does. Without it a pair
of equal builds runs at all of STARTS, so that the node's scan meets the
coordinator in different states, and any other pair at 7s. A later start makes
the run longer by the same time.

--chip selects the model: 8258 (default) or 8269; the images must be built for it.
"""
import argparse
import concurrent.futures as cf
import os
import pathlib
import subprocess
import sys

NODES = {"router": "sampleLight", "switch": "sampleSwitch", "contact": "sampleContactSensor"}
TC_LINK_KEY = "5a:69:67:42:65:65:41:6c:6c:69:61:6e:63:65:30:39"
FIELDS = ["frame.time_relative", "wpan.src16", "wpan.dst16", "wpan.cmd", "wpan.assoc.status", "wpan.seq_no",
          "zbee_nwk.src", "zbee_nwk.dst", "zbee_nwk.cmd.id", "zbee_nwk.cmd.leave.rejoin", "zbee_nwk.security", "zbee_aps.cmd.id",
          "zbee_aps.cluster", "zbee_aps.zdp_cluster", "_ws.col.info"]

MCU = """  - id: {id}
    mcus:
      - id: zb
{chip}
        firmware: {fw}
        start_at: {start}
        radio: {{air: air0, position: [{x}, 0, 1], tx_power_dbm: 10, protocols: [zigbee]}}
"""


CHIPS = {"8258": "        model: tlsr8258\n        variant: F512", "8269": "        model: tlsr8269"}
# Seconds. 7 is the start the other pairs and the run times are set for.
STARTS = [5, 6, 7, 8, 9, 11, 13]


def later(duration, start):
    """The run time for a node that starts at start."""
    return "%ds" % (int(duration.rstrip("s")) + max(0, int(start.rstrip("s")) - 7))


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


def associations(fr):
    """Successful Association Responses, MAC retries not counted."""
    return len({f["wpan.seq_no"] for f in fr
                if num(f["wpan.cmd"]) == 2 and num(f["wpan.assoc.status"]) == 0})


def commands_secured(fr):
    """No NWK command in the clear, except rejoin request and response."""
    return not any(num(f["zbee_nwk.cmd.id"]) not in (None, 6, 7) and
                   f["zbee_nwk.security"] in ("0", "False") for f in fr)


def check_chain(fr):
    """The second device that announces itself talks to the coordinator and back."""
    nodes = []
    got = dict.fromkeys(["router_joined", "node_joined", "to_coordinator", "from_coordinator"], False)
    for f in fr:
        src, dst = f["zbee_nwk.src"], f["zbee_nwk.dst"]
        if num(f["zbee_aps.zdp_cluster"]) == 0x0013 and src not in nodes:
            nodes.append(src)
            continue
        aps = f["zbee_aps.zdp_cluster"] or f["zbee_aps.cluster"] or f["zbee_aps.cmd.id"]
        if len(nodes) > 1 and aps:
            got["to_coordinator"] |= src == nodes[1] and num(dst) == 0
            got["from_coordinator"] |= dst == nodes[1] and num(src) == 0
    got["router_joined"] = len(nodes) > 0
    got["node_joined"] = len(nodes) == 2
    return got


def check(fr, probe=False):
    """Milestones of an association join under centralized security."""
    node = None
    got = dict.fromkeys(["associated", "transport_key", "device_annce", "app_data"], False)
    if probe:
        got.update(self_request=False, rejoin_answered=False, rejoined=False, left_to_rejoin=False,
                   back=False, left=False, joined_again=False)
    for f in fr:
        if probe and node and f["zbee_nwk.src"] == node:
            if num(f["zbee_aps.cluster"]) == 0xfc01:
                got["self_request"] = True
            if num(f["zbee_aps.cluster"]) == 0xfc02:
                got["rejoined"] = True
            if got["left_to_rejoin"] and num(f["zbee_aps.cluster"]) == 0xfc03:
                got["back"] = True
            if num(f["zbee_nwk.cmd.id"]) == 4:
                flag = f["zbee_nwk.cmd.leave.rejoin"].split(",")[0]
                got["left_to_rejoin" if flag in ("1", "True") else "left"] = True
        if probe and num(f["zbee_nwk.cmd.id"]) == 7:
            got["rejoin_answered"] = True
        if got.get("left") and num(f["zbee_aps.zdp_cluster"]) == 0x0013:
            got["joined_again"] = True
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


def simulate(args, name, exponent, mcus, seconds):
    d = args.out / name
    d.mkdir(parents=True, exist_ok=True)
    (d / "s.yaml").write_text(
        "version: 1\nworld:\n  seed: %d\n  radio:\n    - {id: air0, model: log_distance, "
        "reference_loss_db: 40, path_loss_exponent: %s}\ndevices:\n" % (args.seed, exponent)
        + "".join(mcus) + 'attach:\n  - {endpoint: air0, sink: "pcap:air.pcap"}\n')
    with open(d / "log", "w") as log:
        rc = subprocess.run([str(args.emulator), "sim", "s.yaml", "--for", seconds], cwd=d,
                            stdout=log, stderr=subprocess.STDOUT, timeout=args.timeout).returncode
    fr = frames(d / "air.pcap")
    with open(d / "air.txt", "w") as out:
        for f in fr:
            out.write("  ".join(f[k] or "-" for k in FIELDS) + "\n")
    return rc, fr


def run(args, coord, build, role, start):
    img = args.images.resolve()
    name = "%s-%s-%s-%s" % (coord, build, role, start)
    rc, fr = simulate(args, name, 2.5, [
        MCU.format(chip=CHIPS[args.chip], id="c", fw=img / ("sampleGW-%s.bin" % coord), start="0s", x=0),
        MCU.format(chip=CHIPS[args.chip], id="n", fw=img / ("%s-%s.bin" % (NODES[role], build)), start=start, x=4)],
        later(args.probe_time if build.endswith("-probe") else args.time, start))
    probe = build.endswith("-probe")
    got = check(fr, probe)
    got["no_extra_association"] = associations(fr) <= (2 if probe else 1)
    got["commands_secured"] = commands_secured(fr)
    return name, rc, len(fr), got


def run_chain(args, coord, router, build, role):
    """The path loss lets a frame through 2.5 m (-70 dBm) but not 5 m (-100 dBm)."""
    img = args.images.resolve()
    name = "chain-%s-%s-%s-%s" % (coord, router, build, role)
    rc, fr = simulate(args, name, 10, [
        MCU.format(chip=CHIPS[args.chip], id="c", fw=img / ("sampleGW-%s.bin" % coord), start="0s", x=0),
        MCU.format(chip=CHIPS[args.chip], id="r", fw=img / ("sampleLight-%s.bin" % router), start="7s", x=2.5),
        MCU.format(chip=CHIPS[args.chip], id="n", fw=img / ("%s-%s.bin" % (NODES[role], build)), start="15s", x=5)],
        args.chain_time)
    got = check_chain(fr)
    got["commands_secured"] = commands_secured(fr)
    return name, rc, len(fr), got


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--emulator", type=pathlib.Path, required=True)
    p.add_argument("--images", type=pathlib.Path, required=True)
    p.add_argument("--out", type=pathlib.Path, required=True)
    p.add_argument("--pair", action="append", default=[])
    p.add_argument("--chain", action="append", default=[])
    p.add_argument("--chain-time", default="30s")
    p.add_argument("--role", action="append", choices=NODES)
    p.add_argument("--chip", choices=CHIPS, default="8258")
    p.add_argument("--start", action="append", help="start of the node, whole seconds")
    p.add_argument("--time", default="25s")
    p.add_argument("--probe-time", default="65s", help="time of a -probe node, which does more")
    p.add_argument("--timeout", type=int, default=100)
    p.add_argument("--seed", type=int, default=1)
    args = p.parse_args()
    args.emulator = args.emulator.resolve()
    jobs = [(c, n, role, start) for c, n in (pair.split(":") for pair in args.pair)
            for role in args.role or NODES
            for start in args.start or (["%ds" % t for t in STARTS] if c == n else ["7s"])]
    jobs = [(run, j) for j in jobs]
    jobs += [(run_chain, (*c.split(":"), role)) for c in args.chain for role in args.role or NODES
             # Equal images have equal IEEE addresses.
             if role != "router" or c.split(":")[1] != c.split(":")[2]]
    bad = 0
    with cf.ThreadPoolExecutor(max(1, (os.cpu_count() or 4) // 2)) as pool:
        futures = {pool.submit(f, args, *j): j for f, j in jobs}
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
            print("%s %-36s rc=%d frames=%d%s" % ("ok  " if ok else "FAIL", name, rc, count,
                                                 " missing: " + ", ".join(missing) if missing else ""))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
