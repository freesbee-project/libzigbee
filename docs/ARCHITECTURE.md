# Architecture

Behaviour is in `docs/spec/`; this file says how the code is divided. The
internal headers named below are the contracts between modules and are changed
only by whoever coordinates the work, not by the author of one module.

## Layers

    application, ZCL, BDB, GP proxy/sink   (open SDK code)
    zbapi  zdo  bdb  af  gp
              aps  <-->  ss
                  nwk
                  mac
    common (buffers, queues, one-second clock)
    radio driver, AES, NV, timers          (open SDK code)

## Files

| Module | Internal headers | Sources |
|---|---|---|
| common | `zbi.h`, `zbi_tick.h` | `zb_buffer.c`, `zb_task_queue.c`, `second_clock.c` |
| mac | `mac_if.h`, `mac_int.h` | see `mac_int.h` |
| nwk | `nwk_if.h`, `nwk_int.h` | see `nwk_int.h` |
| ss | `ss_if.h`, `ss_int.h` | see `ss_int.h` |
| aps | `aps_if.h`, `aps_int.h` | see `aps_int.h` |
| af | none | `af_data.c` |
| zdo | `zdo_if.h`, `zdo_int.h` | see `zdo_int.h` |
| zbapi | none | `zb_init.c`, `zb_api.c`, `zb_zdp_api.c` |
| bdb | none | `bdb_base.c` |
| gp | none | `gp_stub.c`, `gp_base.c`, `gp_sec.c` |

A file that exists only in some roles is compiled in all of them and guards its
whole content with the role macro. `ZB_ROUTER_ROLE` covers router and
coordinator.

## Execution model

Main context runs everything except the radio path. Interrupt context: the
functions of `mac.md` 2 (RAM code), the buffer and queue services, the CSMA
timer callback. State shared with an interrupt is changed with interrupts
masked.

A layer is entered by

- a primitive in a layer queue (`tl_zbPrimitivePost`), for requests going down
  (`TL_Q_HIGH2NWK`, `TL_Q_NWK2MAC`) and MAC results going up (`TL_Q_MAC2NWK`);
- a task (`TL_SCHEDULE_TASK`), for NLME confirms to ZDO, NLDE confirms and
  indications to APS, and APS indications and confirms to AF;
- a direct call, only where an internal header declares it.

A callback never runs inside the request that causes it.

## Buffers and memory

- One owner at a time; a function that takes a `zb_buf_t *` consumes it unless
  its comment says otherwise. Every path ends in free, pass on or reuse.
- A primitive structure starts the data area; the frame or payload lies towards
  the end. Before writing a new primitive over an old one, save what is needed.
- A layer adds its header in front of the payload in place. Internally built
  payloads use `tl_bufInitalloc`, which leaves room for the MIC.
- Small long-lived objects may come from `ev_buf_allocate`; packet buffers are
  not held while waiting for a remote party, except where a specification says
  so.
- Application tables (`g_mPool`, neighbour, address map, routing, binding, ...)
  are sized by run-time variables, never by the `*_NUM` macros.

## Timers

- `ev_timer_taskPost` draws on a shared pool of 24 entries and can fail. Use it
  for waits whose loss only delays or ends a procedure that can be repeated,
  and handle NULL.
- A timer that must not fail (acknowledgement wait, poll window, scan, the
  one-second clock) is a module-owned `ev_timer_event_t` with `ev_on_timer`, or
  a deadline checked from the module's task procedure.
- Coarse ageing in seconds uses the one-second clock (`zbi_tick.h`).

## State ownership

| State | Owner | Others |
|---|---|---|
| `g_zbMacCtx` | mac | read |
| `g_zbInfo.macPib` | mac, nwk | read |
| `g_zbNwkCtx`, `g_zbInfo.nwkNib`, neighbour, address, routing tables | nwk | `joined`, `user_state`, `is_factory_new` as `nwk.md` 3.1 |
| `ss_ib`, key pairs | ss | BDB and API fields as `ss.md` 2.1 |
| `aps_ib`, `g_zbInfo` (definition) | zbapi | APS, ZDO, BDB write fields |
| binding table, transmission cache | aps | read |
| `zdo_cfg_attributes` | zdo | setters |

## Choices made here

- Every frame NWK hands to the MAC ends in `nwk_txDone`, identified by the
  MCPS handle; NWK keeps no per-frame records. Relayed frames and broadcast
  repeats use the two internal handles below 0xC2.
- Inter-PAN requests go from APS to NWK by a direct call
  (`nwk_interPanDataReq`), since the request structure cannot mark them.
- The MAC keeps indirect frames as copies in `ev_buf` memory, not in packet
  buffers, except where the confirm has to travel in the request buffer.

## Verification

Each module: builds for the three roles without warnings. The whole: exported
symbols (`scripts/check_exports.sh`), the SDK samples linked and run in mcuemu,
alone and against vendor builds (`README.md`). Pure functions (CCM*, hashes,
frame codecs) also get tests in `tests/`.
