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
| common, mac | agent S1 | pending | - | - |
| nwk | agent S2 | pending | - | - |
| aps, ss, af | agent S3 | pending | - | - |
| zdo, zbapi, bdb, gp | agent S4 | pending | - | - |
