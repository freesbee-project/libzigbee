# Provenance

`src/sdk/` is a verbatim copy of headers of the Telink Zigbee SDK (Apache-2.0).

`docs/spec/exports-*.txt` lists the symbols defined by the vendor archives
(`nm`) whose names also occur in the SDK headers or open SDK sources.

The TC32 build settings in `tests/sdk_apps/Makefile` come from the SDK's own
Eclipse project.

Standards: Zigbee specification 05-3474-22, ZCL 07-5123-08. The Base Device
Behavior, Green Power and IEEE 802.15.4 documents were not available as files.

Audit reports and working notes are not part of the repository.

| Module | Specification author | Audit | Implementer | Similarity check |
|---|---|---|---|---|
| common, mac | agent S1 | separate agent, pass after edits, spec/audit-common-mac.md | - | - |
| nwk | agent S2 | separate agent, pass after edits, spec/audit-nwk.md | - | - |
| aps, ss, af | agent S3 | separate agent, pass after edits, spec/audit-aps-ss-af.md | - | - |
| zdo, zbapi, bdb, gp | agent S4 | separate agent, pass after edits, spec/audit-zdo-zbapi-bdb-gp.md | - | - |

`port-commits.md`, `port-configs.md` and the MAC no-ack rule of `aps.md` were
written later (2026-12-23) by a separate specification session with Haiku
subagents, started outside this repository, from the history of the port. A
separate Haiku auditor passed them on the third pass (`audit-port-commits-2.md`,
recorded by the author from the auditor's reports). The implementing session
opened them only after that. Most diffs of Zephyr-layer commits were not reread
by the auditor.

The author of `zbapi.md` had copied the values of two master keys into a draft.
The audit found them; they were removed before the first commit of the file and
before any implementer started. `scripts/cleanroom/check_keys.py` guards against
a repeat.

The coordinating session wrote the build files, test harness and decisions. It
saw reports of the authors and auditors and passages of the specifications, not
the old sources.

The architecture (`docs/ARCHITECTURE.md`) and the internal headers were written
by the implementing coordinator from the specifications and the SDK headers, in
a session started in this repository. It did not open the reconstructed
library, the port, the audits, the port notes or a disassembly.

## Implementation

| Files | Implementer | Inputs besides this repository |
|---|---|---|
| `src/common` sources | subagent (Haiku) of the coordinator | open SDK `proj/os/ev_timer.c` for the timer callback convention |
| `src/ss/ss_ccm.c`, `tests/host` | subagent (Haiku) of the coordinator, adjusted by the coordinator | R22 annexes A, B, C |
| `src/mac` sources | four subagents (Haiku) of the coordinator | - |
| `src/nwk/nwk_tx.c`, `src/nwk/nwk_rx.c` | subagent (Haiku) of the coordinator | - |
| `src/nwk/nwk_addr_map.c`, `src/nwk/nwk_neighbor.c` | subagent (Haiku) of the coordinator | - |
| `src/nwk/nwk.c`, `src/nwk/nwk_nv.c` | subagent (Haiku) of the coordinator | - |
| `src/nwk/nwk_hdr.c`, `src/nwk/nwk_cmd.c` | subagent (Haiku) of the coordinator | - |
| `src/nwk/nwk_brc.c`, `src/nwk/nwk_link.c` | subagent (Haiku) of the coordinator | - |
| `src/nwk/nwk_route.c`, `src/nwk/nwk_pend.c` | subagent (Haiku) of the coordinator | - |
| `src/nwk/nwk_discovery.c`, `src/nwk/nwk_join.c` | subagent (Haiku) of the coordinator | - |
| `src/nwk/nwk_parent.c`, `src/nwk/nwk_formation.c` | subagent (Haiku) of the coordinator | - |
| `src/nwk/nwk_leave.c`, `src/nwk/nwk_enddev.c`, `src/nwk/nwk_conflict.c` | subagent (Haiku) of the coordinator | - |
| `src/ss/ss_ib.c`, `src/ss/ss_frame.c` | subagent (Haiku) of the coordinator | - |
| `src/ss/ss_cmd.c`, `src/ss/ss_tc.c` | subagent (Haiku) of the coordinator | - |
| `src/aps/aps.c`, `src/aps/aps_tx.c`, `src/aps/aps_frag.c` | subagent (Haiku) of the coordinator | - |
| `src/aps/aps_rx.c`, `src/aps/aps_bind.c`, `src/aps/aps_intrp.c` | subagent (Haiku) of the coordinator | - |
| `src/af`, `src/bdb` sources | subagent (Haiku) of the coordinator | - |
| `src/zdo` sources | three subagents (Haiku) of the coordinator, adjusted by the coordinator | - |
| `src/zbapi` sources | subagent (Haiku) of the coordinator | - |
| `src/gp` sources | subagent (Haiku) of the coordinator | - |
| integration fixes in `nwk`, `aps`, `zdo` | coordinator | specifications in `docs/spec`, captures of emulator runs (vendor archives as a black box) |
| building without the ABI flags, width checks | coordinator | captures of emulator runs |
| requests to self, `ss_networkForget`, descriptor responses, `tests/sdk_apps/probe.c` | coordinator | `docs/spec/port-commits.md` sections 1-2, open SDK sources, captures of emulator runs (vendor archives as a black box) |
| critical findings of the code review of 2026-12-24, host tests of single modules (`tests/host/unit`) | coordinator | `docs/spec/fixes-review-2026-12-24.md`, open SDK sources, public standards, emulator runs (vendor archives as a black box) |
| important findings of the same review, sections SS and NWK management; rejoin step of the probe node | coordinator | `docs/spec/fixes-review-2026-12-24.md`, open SDK sources, public standards, emulator runs (vendor archives as a black box) |
| important findings of the same review, section APS; lost beacon request of a scan | coordinator | `docs/spec/fixes-review-2026-12-24.md`, open SDK sources, public standards, emulator runs (vendor archives as a black box) |
| important findings of the same review, section NWK data path | coordinator | `docs/spec/fixes-review-2026-12-24.md`, public standards, open SDK headers, emulator runs (vendor archives as a black box) |
| important findings of the same review, section ZDO, zbapi, BDB, GP | coordinator | `docs/spec/fixes-review-2026-12-24.md`, open SDK sources, public standards, emulator runs (vendor archives as a black box) |
| important findings of the same review, section MAC; size of the router image | coordinator | `docs/spec/fixes-review-2026-12-24.md`, public standards, open SDK sources, compiler output for our own sources and symbol names of our own images, emulator runs (vendor archives as a black box) |
| freshness of frames under the previous network key (review SS I7) | coordinator | `docs/spec/fixes-review-2026-12-24.md`, public standards, open SDK headers and samples, emulator runs (vendor archives as a black box) |
| flash and RAM reduction | coordinator | `docs/spec/size-optimization.md`, `docs/spec/size-hints.md` and its draft patch (both made from this repository only), open SDK sources, compiler output for our own sources, emulator runs (vendor archives as a black box) |
| deviations D1 and D3 of the size work | coordinator, on the maintainer's decision (ss.md 4.2 edited) | `docs/spec/size-hints.md`, open SDK headers |
| end device flash reduction (E1-E3) | coordinator | `docs/spec/size-hints.md`, `nwk*.md`, `mac.md`, open SDK headers and samples, host tests, emulator runs |
| denser APS fragmentation and inter-PAN | coordinator | `aps.md`, open SDK headers, the previous code of this repository, compiler output for our own sources, host tests, emulator runs (vendor archives as a black box) |
| RAM and code density (size-hints-2.md, density-budgets.md part 1) | coordinator | `docs/spec/size-hints-2.md` and the draft patches beside the repository, `density-budgets.md` part 1, open SDK sources, compiler output for our own sources, host tests, emulator runs (vendor archives as a black box) |
| TLSR8269 build, free-RAM check, stack depth | coordinator | open SDK sources and boot files, `-S` output of our own and the open SDK sources, symbol names of our own images, emulator runs; `platform/chip_826x/*.h` and `board_826x_dongle.h` added to `src/sdk/` verbatim; vendor archives linked for the total free RAM only |
| RAM reduction (size-ram.md A-F) | coordinator | the task file size-ram.md, `docs/spec/`, sources of this repository and of the open SDK, emulator runs; a patched copy of the SDK `ev_timer.c` under `build/` to count busy timers; vendor archives linked for the total free RAM and image size only |
| the time per channel of an active and an orphan scan counts from the end of the request | agent | `docs/spec/mac.md`, sources of this repository and of zephyr-zb, host tests, runs of native_sim networks |
| Simple_Desc responses longer than a ZDO command; reception before the rejoin that ends a leave | agent | `docs/spec/zdo.md`, sources of this repository and of the open SDK, host tests, emulator runs; the fixes follow those made earlier in zephyr-zb3, itself from this repository |
| a broadcast permit join that is not applied to the device itself is reported as a failure | agent | `docs/spec/zdo.md`, sources of this repository, host tests; found and fixed first in zephyr-zb3, itself from this repository |

Hashes of the annex C test vectors were added to
`scripts/cleanroom/public_keys.txt` after checking that each value occurs in the
text of the standard.
