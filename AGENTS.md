# Working in this repository

An independent implementation of the closed part of the Telink Zigbee SDK. It
builds `libzb_ed.a`, `libzb_router.a` and `libzb_coordinator.a` for the TC32
core.

## Clean-room rules

An earlier library was reconstructed from disassembly. People and agents who
write code here must not have read it.

- **Implementers and testers** read this repository, the open sources of the
  Telink SDK and public standards. They do not open the reconstructed library,
  the stack core of zephyr-zigbee (imported from it), or a disassembly of any
  stack archive. Vendor archives may be linked and run as a black box.
- **Specification authors and auditors** may read everything, write only in
  `docs/spec/`, and never write code here. See `docs/spec-rules.md`.
- A gap in a specification is reported to the maintainer, not filled from the old code.
- `.claude/settings.json` (a copy of `scripts/cleanroom/settings.json`) blocks the
  forbidden paths for sessions started here. Specification authors work from a
  session started elsewhere.
- Never commit key material. Run `scripts/cleanroom/check_keys.py` before each commit.
- Record who did what in `docs/PROVENANCE.md`.

## Rules for the code

- `src/sdk/` is a verbatim copy of the vendor headers. Never edit or format it.
- What `src/sdk/` declares is the external contract: names, types, layouts.
  Everything else is ours to design; see `docs/ARCHITECTURE.md`.
- A role difference is selected by the `ZB_*_ROLE` macros of the SDK.
- Validate every length before reading a received frame.
- Do not assume a layout: the library is built with and without
  `-fpack-struct -fshort-enums -fshort-wchar`. Read and write frames field by
  field, and give their lengths as constants, never as `sizeof` a structure.
- Do not assume widths: pointers may be 64 bits, `int` 16 bits. Widen before
  shifting or multiplying. Run `scripts/check_widths.sh` before each commit.
- C99 as accepted by GCC 4.5.1; `/* */` comments; format with `.clang-format`.
- One logical change per commit, subject prefixed with the module.
