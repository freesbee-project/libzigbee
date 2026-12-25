# Common services: packet buffers, task queues, one-second service

Sources: SDK headers (`zb_buffer.h`, `zb_task_queue.h`, `zb_common.h`, `ev*.h`);
open SDK sources (configuration, OS services, radio driver glue, power
management, sample applications); observed behaviour of the existing stacks.
No public standard covers this module.

"Shall" is a requirement. "Observed" marks how existing builds behave where that
differs from the requirement or is only informative.

## 1. Build and ABI constraints

- The library is linked with application-side objects that define the tables and
  their sizes. The application may choose other sizes than the ones visible when
  the library was compiled. The library shall therefore take every size from the
  run-time variables and never from the compile-time macros:

| Variable | Meaning | Default |
|---|---|---|
| `ZB_BUF_POOL_SIZE` | buffers in `g_mPool` | 18 end device, 36 router and coordinator (8258) |
| `zbBufferSizeGet()` | octets occupied by `g_mPool` | – |
| `ZB_TASKQ_USERUSE_SIZE` | entries in `taskQ_user`, a power of two | 32 |
| `RX_ZBBUF_OFFSET` | octets between buffer start and radio receive area | 32 |

- `g_mPool`, `taskQ_user` and these variables are defined by the open SDK
  configuration file, not by the library.
- Everything is compiled with packed structures and short enums. Primitive
  structures in a buffer may be unaligned; fields shall be accessed through the
  SDK types, not through assumed offsets, and multi-octet values inside frames
  shall be read and written octet-wise.
- Values on air and in frame buffers are little-endian unless stated otherwise.
  A small shared helper for reading a 16-bit little-endian value from two octets
  is useful to all layers; its form is free.
- A frame length or count from the air is checked before the octets it covers are
  read.

## 2. Execution contexts

- Main context: the endless loop calls `ev_main()` (software timers, pollers),
  then `tl_zbTaskProcedure()`.
- Interrupt context: radio receive and transmit interrupts and the hardware
  timer used for CSMA back-off.
- Functions marked "ISR" below may be called in both contexts. They shall protect
  their state with `drv_disable_irq()` / `drv_restore_irq()` (nestable), keep the
  masked section short, and be placed in RAM (`_attribute_ram_code_`), because the
  radio interrupt calls them.

## 3. Packet buffer

### 3.1 Layout visible to users

A `zb_buf_t` has a data area of `ZB_BUF_SIZE` (192) octets followed by
`zb_buf_hdr_t`, a link pointer and two counters. The start of the data area is
the start of the structure, so a `zb_buf_t *` is also a pointer to the primitive
stored in it. Buffers start on a 4-octet boundary.

Two things share the data area:

- a primitive structure (request, confirm or indication) at offset 0;
- a frame or payload towards the end. Lower layers add their headers in front of
  the payload, in place. The free space between primitive and payload is the
  headroom.

A layer that replaces the primitive by its own shall first save the fields it
still needs, since old and new primitives overlap.

### 3.2 Header fields

| Field | Meaning | Written by |
|---|---|---|
| `id` | primitive identifier of a queued message | `tl_zbPrimitivePost` |
| `handle` | handle of the frame in transit, matched by the confirm. Upper layers may use it as scratch while they own the buffer. 0xFF after release | owner |
| `rssi` | dBm. After receive: strength of the frame. After transmit: strength of the acknowledgement, -110 when none came | MAC |
| `used` | 1 between allocation and release | buffer service only |
| `macTxFifo` | 1 while a data frame belongs to the MAC (transmit queue or indirect queue) | MAC |
| `leaveRejoin` | a leave carries the "rejoin" option | NWK, read by ZDO |
| `active` | the MAC's reserved command buffer holds an unsent frame | MAC |
| `pending` | the parent announced more data in the frame just received (sleepy end device only) | set by MAC, cleared by NWK |
| `rejoinStartAgain` | a rejoin attempt is to be repeated | ZDO |

`allocCnt` and `freeCnt` count allocations and releases of that buffer since
initialisation. `g_mPool.usedNum` is the number of buffers in use. `g_mPool.head`
and `next` form the free list and are private to the service.

### 3.3 Receive layout

- `tl_getRxBuf()` gives the radio driver a receive area that starts
  `RX_ZBBUF_OFFSET` octets into a freshly allocated buffer. The radio writes at
  most `RF_PKT_BUFF_LEN` (144) octets there: its own prefix
  (`ZB_RADIO_RX_HDR_LEN`, 5 octets on the 8258), the MAC frame, its suffix.
- `tl_phyRxBufTozbBuf()` and `tl_zbBufToPhyRxBuf()` convert between the start of
  the receive area and the start of the buffer; each is the inverse of the other.
- Consequence: an indication written at offset 0 must not destroy payload that is
  still needed. An indication larger than the space in front of the payload
  requires moving the payload within the buffer first.

### 3.4 Functions

**`tl_zbBufferInit`** – all roles. Clears the pool (its run-time size) and makes
every buffer free. Main context, at cold start only: not after wake-up from sleep
with RAM retention.

**`zb_buf_allocate`** – all roles, ISR. Returns a free buffer, or NULL when there
is none. On success the whole data area and the header are zero, `used` is 1 and
the counters are updated. On failure `g_sysDiags.packetBufferAllocateFailures` is
incremented.

**`tl_getRxBuf`** – all roles, ISR. Allocation for the radio driver as in 3.3;
NULL when no buffer is free. The driver then drops the frame and keeps its old
receive area.

**`zb_buf_free`** – all roles, ISR. Returns the buffer to the pool, sets `used`
to 0 and `handle` to 0xFF. Returns `BUFFER_SUCC`; callers do not check the value.
The content after release is undefined.
- Misuse is reported with `ZB_EXCEPTION_POST`, after which the pool must still be
  consistent; the wrong release is ignored.
  - NULL or an address outside the pool:
    `SYS_EXCEPTTION_ZB_BUFFER_EXCEPTION_FREE_OVERFLON`.
  - buffer not in use, or still owned by the MAC (`macTxFifo` set):
    `SYS_EXCEPTTION_ZB_BUFFER_EXCEPTION_FREE_MULTI`.
  - free list found corrupt, in allocation or release:
    `SYS_EXCEPTTION_ZB_BUFFER_EXCEPTION`.
- Ignoring the wrong release is a requirement, although existing builds do not
  protect the pool in that case. Such a buffer stays with its present owner.
- Releasing the buffer the MAC reserved for its own commands
  (`g_zbMacCtx.txRawDataBuf`) is a silent no-op returning `BUFFER_SUCC`.

**`zb_buf_clear`** – all roles, ISR. Sets the header to zero except `used`. The
data area, link and counters do not change.

**`is_zb_buf`** – all roles, ISR. TRUE when the address lies inside the pool, FALSE
otherwise, NULL included. A pointer into the data area of a buffer counts as inside.
It tells packet buffers from other task arguments, and a debug variant of the SDK memory
helpers uses it to check a destination address. It says nothing about whether the
buffer is in use.

**`tl_bufInitalloc(buffer, size)`** and `TL_BUF_INITIAL_ALLOC` – all roles.
Reserves room for a payload of `size` octets in the data area and returns its
address. Contract:
- the address is a multiple of 4 from the start of the data area;
- at least 8 octets remain free behind the payload, for a 4-octet integrity code
  and the frame check sequence;
- subject to that, the payload lies as close to the end of the data area as
  possible, so all other space is headroom;
- nothing is recorded or cleared: a second call with the same size gives the same
  address, and the caller makes sure that headers and payload do not run into the
  primitive at offset 0;
- `size` up to 184 is valid.

**`TL_COPY_BUF`** copies the data area and `id`, `handle` and `rssi`, but no flags.
A user who copies a buffer shall convert pointers into the source to the same
offset in the copy.

### 3.5 Ownership

A buffer has one owner. Posting it or passing it to a primitive transfers
ownership; the receiver releases it or passes it on. The usual pattern is reuse:
the confirm of a request travels in the buffer of the request. The radio driver
permanently owns one buffer and the MAC reserves one, so two fewer than the pool
size are available to the stack.

## 4. Task queues

### 4.1 Queues

| Index | Direction | Depth | Element |
|---|---|---|---|
| `TL_Q_EV_TASK` | anything to main context | `ZB_TASKQ_USERUSE_SIZE` | callback and argument |
| `TL_Q_MAC2NWK` | MAC to NWK | 16 | buffer, primitive in `hdr.id` |
| `TL_Q_NWK2MAC` | NWK to MAC | 16 | as above |
| `TL_Q_HIGH2NWK` | APS, ZDO to NWK | 16 | as above |
| `TL_Q_NWK2HIGH` | reserved; no known user | 16 | as above |

Each queue is first-in first-out. A queue is full exactly when it holds as many
entries as its depth, at any time and after any number of messages.

`taskQ_user` (index `TL_Q_EV_TASK`) is visible in the SDK header. Its two indices
run freely modulo 256 and their difference is the number of entries. Only this
module writes it.

### 4.2 Functions

**`zb_sched_init`** – all roles. Empties all queues. Cold start only.

**`tl_zbTaskQPush(index, task)`** – all roles, ISR. Copies the task into the queue.
Returns `ZB_RET_OK`, or `ZB_RET_OVERFLOW` when it is full; then nothing changes
and the caller still owns the argument. When the argument is a packet buffer that
is not in use, `SYS_EXCEPTTION_ZB_BUFFER_EXCEPTION` is reported; the entry is queued
all the same. An index outside the table is a caller error and shall be refused with
`ZB_RET_OVERFLOW`.

**`tl_zbTaskQPop(index, taskInfo)`** – all roles, ISR. Removes the oldest entry and
copies it to `taskInfo`. Returns non-NULL on success; NULL on an empty queue, with
both fields of `taskInfo` set to NULL. Users read the copy, not the returned
address, which a later push may overwrite. A packet buffer that is no longer in use is
reported as for push, and still delivered. An index outside the table gives NULL.

**`tl_zbTaskPost(function, argument)`** (`TL_SCHEDULE_TASK`) – all roles, ISR.
Queues a call of the function in main context.
- Returns `ZB_RET_OK` or `ZB_RET_OVERFLOW`.
- On overflow the argument is consumed: a packet buffer goes back to the pool, an
  event buffer (`is_ev_buf`) is released with `ev_buf_free`. The caller must not
  use or release it again. The report is `SYS_EXCEPTTION_ZB_TASK_POST` for a packet
  buffer, `SYS_EXCEPTTION_EV_TASK_POST` for an event buffer, and
  `SYS_EXCEPTTION_COMMON_TASK_POST` for any other argument.
- The argument may be a plain number cast to a pointer.

**`tl_zbPrimitivePost(queue, primitive, buffer)`** – all roles, ISR. Stores the
primitive identifier in the buffer header and queues the buffer in one of the four
layer queues.
- Returns `ZB_RET_OK` or `ZB_RET_OVERFLOW`.
- NULL is a programming error, reported as `SYS_EXCEPTTION_ZB_BUFFER_OVERFLOWN`;
  nothing is queued and the result is `ZB_RET_OVERFLOW`.
- Overflow of `TL_Q_MAC2NWK`: buffers of `MAC_MLME_BEACON_NOTIFY_IND` and
  `MAC_MCPS_DATA_IND` are released silently, since losing them is normal under
  load. Any other primitive stays with the caller, who sees the return value.
- Overflow of another queue: `SYS_EXCEPTTION_ZB_TASK_POST` is reported and the
  buffer stays with the caller.
- A caller who keeps the buffer after an overflow shall release it or retry.

**`tl_zbTaskProcedure`** – all roles, once per main-loop pass. Gives each consumer
a bounded amount of work, in this priority order:
1. MAC: `tl_zbMacTaskProc()`, see mac.md;
2. NWK: `tl_zbNwkTaskProc()`, at most one message from above and one from the MAC;
3. at most one entry of `TL_Q_EV_TASK`;
4. `zdo_ssInfoUpdate()`, which stores changed security data when due.

An entry whose function is NULL is skipped. A callback may post further tasks; they
run in later passes. Callbacks run with interrupts enabled and must not block for long. A message with an unknown
primitive identifier shall be released by the layer that takes it.

**`tl_zbUserTaskQNum`** – all roles, ISR. Number of entries waiting in
`TL_Q_EV_TASK`. The MAC uses it to drop received frames before the queue is full.

**`zb_isTaskDone`** – all roles. Non-zero only when all five queues are empty. The
power management asks this, together with `tl_stackBusy()`, before it sleeps. A
message waiting in any of the layer queues therefore counts as unfinished work.

## 5. One-second service

A periodic software timer of 1000 ms drives all coarse ageing in the stack.

- `os_init` starts it if it is not already running, both at cold start and after
  wake-up with RAM retention. The start is an internal service to start-up, not an
  exported symbol. Starting it twice has no effect.
- **`secondClockStop`** – all roles. Stops it. Stopping a stopped clock is
  harmless. `apsCleanToStopSecondClock()` calls it just before sleep, when no APS
  work depends on it.
- Each second it advances an up-time counter in seconds, which stays at its maximum
  instead of wrapping. The counter does not advance while the clock is stopped. The
  NWK layer compares it with `LONG_UPTIME_THRESHOLD` (86400 s) for the `long_uptime`
  bit of the beacon payload.
- Each second it then gives a tick to these clients, in main context. The order
  between clients carries no meaning.

| Client | Roles |
|---|---|
| APS: acknowledgement waiting and retry; duplicate table ageing | all |
| APS: parent announcement delay | router, coordinator |
| Green Power: duplicate table | router, coordinator |
| MAC: indirect transaction expiry (mac.md 8.2) | router, coordinator |
| NWK: ageing of its tables and link status sending (nwk.md 6) | router, coordinator |
| Security: Trust Center link-key entry ageing | coordinator |

A module specification may name further work for this tick, also for the end device.
How clients are connected to the service is free.

Starting the service shall never fail for lack of resources. The timers of
`ev_timer_taskPost` come from a pool of 24 entries that may be used up;
`ev_on_timer` with an event object owned by the caller does not depend on it.

**Timers of rarely used services** (PAN ID and address conflicts, channel
change, leave, fragmentation, GP channel, End Device Bind, the waits of the
security services, link status, the ZDO manager's waits, the rejoin response
wait, the broadcast tick) come from that pool and are held only while
they run, to save RAM (`zb_timer.c`). Their times are unchanged and they add no
wakeups. A callback that stops or restarts its own timer leaves the slot it
runs in to end by itself.

## 6. Start-up order

Cold start: event buffers, software timers, queues, packet buffers, one-second
service; then stack initialisation, which allocates packet buffers. After wake-up
with RAM retention only the one-second service is started again; pool and queue
contents are preserved.

## 7. External symbols of this module

ED = end device, R = router, C = coordinator. All have type T (function). The
signature is the one in the named SDK header.

| Symbol | Roles | Declared in | Section |
|---|---|---|---|
| `is_zb_buf` | ED R C | `zb_buffer.h` | 3.4 |
| `secondClockStop` | ED R C | `zb_task_queue.h` | 5 |
| `tl_bufInitalloc` | ED R C | `zb_buffer.h` | 3.4 |
| `tl_getRxBuf` | ED R C | `zb_buffer.h` | 3.4 |
| `tl_phyRxBufTozbBuf` | ED R C | `zb_buffer.h` | 3.3 |
| `tl_zbBufferInit` | ED R C | `zb_buffer.h` | 3.4 |
| `tl_zbBufToPhyRxBuf` | ED R C | `zb_buffer.h` | 3.3 |
| `tl_zbPrimitivePost` | ED R C | `zb_task_queue.h` | 4.2 |
| `tl_zbTaskPost` | ED R C | `zb_task_queue.h` | 4.2 |
| `tl_zbTaskProcedure` | ED R C | `zb_task_queue.h` | 4.2 |
| `tl_zbTaskQPop` | ED R C | `zb_task_queue.h` | 4.2 |
| `tl_zbTaskQPush` | ED R C | `zb_task_queue.h` | 4.2 |
| `tl_zbUserTaskQNum` | ED R C | `zb_task_queue.h` | 4.2 |
| `zb_buf_allocate` | ED R C | `zb_buffer.h` | 3.4 |
| `zb_buf_clear` | ED R C | `zb_buffer.h` | 3.4 |
| `zb_buf_free` | ED R C | `zb_buffer.h` | 3.4 |
| `zb_isTaskDone` | ED R C | `zb_task_queue.h` | 4.2 |
| `zb_sched_init` | ED R C | `zb_task_queue.h` | 4.2 |

`os_init`, `tl_stackBusy`, `zb_init`, `zb_reset`, `zb_info_load`, `zb_info_save`,
`g_zbInfo`, `g_zero_addr`, `g_invalid_addr` and `g_null_securityKey` are declared in
`zb_common.h` but belong to stack initialisation and are specified there. What this
module and the MAC need from them:
- `os_init(isRetention)` performs section 6;
- `tl_stackBusy()` is TRUE while `rf_busyFlag` is non-zero or
  `tl_zbMacStateBusy()` is TRUE.

## 8. Requirements by topic

| Topic | Requirement | Reason |
|---|---|---|
| wrong release of a buffer | reported and ignored | keeps the pool consistent |
| queue-full test | true occupancy | the depth is part of the contract |
| `zb_isTaskDone` | covers all queues | its purpose is to permit sleep |
| unknown primitive | consumer releases the buffer | ownership rule of 3.5 |
