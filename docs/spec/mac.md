# MAC layer

Sources: SDK headers (`tl_zb_mac.h`, `tl_zb_mac_pib.h`, `mac_trx_api.h`,
`mac_phy.h`, `nwk.h`); open SDK sources (radio driver glue, PIB access, default
configuration, sample applications); Zigbee specification 05-3474-22 (R22),
section 3.6.7 and Annex D; IEEE 802.15.4-2006 as public standard, described here in
own words; observed behaviour of the existing stacks.

"Shall" is a requirement. "Observed" marks what existing builds do where that
matters to peers or upper layers. Section 15 lists the choices made between
sources.

## 1. Scope

- 2.4 GHz O-QPSK, channel page 0, channels 11 to 26, 250 kbit/s.
- Non-beacon network only: beacon order 15. Beacons are sent only as answers to
  beacon requests. No GTS, no beacon tracking, no MAC security.
- Not supported: passive scan, MCPS-PURGE, MLME-RX-ENABLE, enhanced beacons.
- Roles: end device (ED), router (R), coordinator (C). "Parent roles" are R and C.

Time units:

| Unit | Value |
|---|---|
| symbol | 16 us |
| unit back-off period | 20 symbols = 320 us |
| base superframe duration | 960 symbols = 15.36 ms |

Software timers have 1 ms resolution; durations are rounded down to whole
milliseconds.

"PAN coordinator" means the coordinator role with a valid `macPANId` (not 0xFFFF).

## 2. Division of work with the radio driver

The open `mac_phy.c` owns the radio and both radio interrupts. The library
provides the functions it calls and calls it in turn.

### 2.1 Receive interrupt

The driver discards frames with a wrong check sequence, a wrong length, or received
while `TX_BUSY` is set in `rf_busyFlag`. For every other frame, in interrupt
context:

1. It asks **`zb_macDataFilter`** whether to keep the frame (section 4).
2. If the frame is kept, it takes a new receive buffer; without one it drops the
   frame and sends no acknowledgement.
3. If the acknowledgement request bit is set, it sends the acknowledgement. In
   parent roles, when the frame is a data request command with a source address, it
   first asks **`tl_zbMacPendingDataCheck`** and sets the frame pending bit in the
   acknowledgement when the answer is `MAC_SUCCESS`. **`tl_zbMacHdrSize`** gives it
   the position of the command identifier.
4. It hands the frame over with **`zb_macDataRecvHandler`**.

The four functions run in interrupt context, shall be in RAM and shall be short: the
acknowledgement is due 192 us after the end of the frame.

**`tl_zbMacHdrSize(frameControl)`** – all roles. Header length in octets, from frame
control to the last address field: 3; plus 2 + 2 or 2 + 8 for a destination with
short or extended address; plus 2 or 8 for a source; plus 2 for the source PAN
identifier when a source is present and PAN compression is off. The result is 3 to 23.
The reserved address mode is filtered out before and needs no defined result. The
function depends on nothing but its argument.

**`zb_macDataRecvHandler(rxBuf, data, len, ackPkt, timestamp, rssi)`** – all roles.
- `rxBuf` is the receive area (common.md 3.3), `data` the first octet of the MAC
  frame inside it, `len` its length including the 2-octet check sequence,
  `timestamp` a system-timer tick value, `rssi` in dBm.
- The library now owns the buffer.
- `ackPkt` set: the acknowledgement completes the frame in transmission if a frame
  is waiting for one and the sequence number matches; otherwise it is ignored. The
  buffer shall be released in every case. Signal strength and pending bit of the
  acknowledgement are kept for 5.3.
- Otherwise parsing is deferred to main context. When `TL_Q_EV_TASK` has 5 or fewer
  free entries the frame is dropped and its buffer released, so that received
  traffic cannot displace internal tasks. The peer has already been acknowledged.

### 2.2 Transmit

- `rf802154_tx_ready(frame, length)` loads a frame; the length excludes the check
  sequence, which the radio adds. A retry needs no new load if nothing else was
  loaded in between.
- `rf802154_tx()` starts the transmission. The library sets `TX_BUSY` between the
  successful channel assessment and this call: while the flag is set,
  `rf_performCCA()` reports a busy channel and received frames are dropped. The
  driver clears it in the transmit interrupt, switches the radio to receive and calls
  **`zb_macDataSendHandler`** (all roles, interrupt context, in RAM): the frame has
  left the antenna.
- `rf_performCCA()` samples the channel for about 128 us and returns `PHY_CCA_IDLE`
  or `PHY_CCA_BUSY`. The radio must be in receive state.
- `rf_setTrxState(RF_STATE_RX / RF_STATE_OFF)` controls the receiver.
- `g_zbMacCtx.status` is read by the driver to choose gain and LQI scale: it shall be
  `ZB_MAC_STATE_ACTIVE_SCAN` during an active scan.
- Hardware timer `TIMER_IDX_3` is reserved for the CSMA back-off. The platform
  initialises it. `drv_hwTmr_set` starts it with a time in microseconds and returns 0
  on success. Its callback runs in interrupt context and returns a negative value to
  stop the timer.
- Bits of `rf_busyFlag` other than `TX_BUSY` have no producer in the open sources; the
  library shall not leave any set, because a non-zero flag prevents sleep.

**`mac_trxInit`** – all roles. Puts transmitter state in idle, empties the transmit
queue and calls `rf_init()`. Used by `tl_zbMacInit`. `rf_init()` takes a packet buffer
for reception and leaves the receiver off.

## 3. MAC frame format

### 3.1 Frame

| Field | Octets | Content |
|---|---|---|
| Frame control | 2 | see below |
| Sequence number | 1 | DSN, or BSN in a beacon |
| Destination PAN | 0 or 2 | present with a destination address |
| Destination address | 0, 2 or 8 | |
| Source PAN | 0 or 2 | present with a source address when PAN compression is 0 |
| Source address | 0, 2 or 8 | |
| Payload | variable | |
| Check sequence | 2 | added and checked by the radio |

Frame control bits:

| Bits | Meaning | Values |
|---|---|---|
| 0–2 | frame type | 0 beacon, 1 data, 2 acknowledgement, 3 command |
| 3 | security enabled | always 0 on transmit |
| 4 | frame pending | |
| 5 | acknowledgement request | |
| 6 | PAN compression (intra-PAN) | |
| 7–9 | reserved | 0 |
| 10–11 | destination address mode | 0 none, 2 short, 3 extended, 1 reserved |
| 12–13 | frame version | always 0 on transmit (R22 Annex D) |
| 14–15 | source address mode | as destination |

The whole frame has at most 127 octets including the check sequence, so at most 125
are built by the library.

Acknowledgement: frame control (type 2, optionally frame pending), sequence number of
the acknowledged frame, check sequence; 5 octets. The driver builds it.

### 3.2 Sequence numbers

`macDSN` is used for data and command frames and incremented by one per new frame,
modulo 256. A retry, and an indirect frame sent again after a later poll, keep their
number. Beacons shall use `macBSN`, in the same way. Both start at random values at cold
start.

### 3.3 Frames sent by the MAC

Frame control is given as the 16-bit value; it goes on air low octet first.

| Frame | Frame control | Dst PAN | Dst | Src PAN | Src |
|---|---|---|---|---|---|
| Beacon | 0x8000 | – | – | own | short |
| Data, unicast in own PAN | 0x8861 | own | short | – | short |
| Data, broadcast in own PAN | 0x8841 | own | 0xFFFF | – | short |
| Association request, short parent address | 0xC823 | parent's | short | 0xFFFF | extended |
| Association request, extended parent address | 0xCC23 | parent's | extended | 0xFFFF | extended |
| Association response | 0xCC63 | own | extended | – | extended |
| Data request, joined device | 0x8863 | own | short | – | short |
| Data request, no short address yet | 0xC863 or 0xCC63 | own | short or extended | – | extended |
| Beacon request | 0x0803 | 0xFFFF | 0xFFFF | – | – |
| Orphan notification | 0xC803 | 0xFFFF | 0xFFFF | 0xFFFF | extended |
| Realignment to an orphan | 0xCC23 | 0xFFFF | extended | own | extended |
| Realignment, broadcast | 0xC803 | 0xFFFF | 0xFFFF | own | extended |
| Disassociation notification | 0xC863 or 0xCC63 | own | short or extended | – | extended |

Data frames with other addressing follow 6.1. The association request, the data request
of a joining device and the association response are sent in the forms above. On receipt
every form listed in R22 tables D-1 to D-3 is recognised: with or without PAN compression,
with source PAN 0xFFFF or the PAN of the parent, and, at a PAN coordinator, without
destination address (4.1).

### 3.4 Command payloads

The first payload octet is the command identifier (`mac_command_frame_id`).

| Id | Command | Following octets |
|---|---|---|
| 0x01 | Association request | capability information (1) |
| 0x02 | Association response | short address (2), status (1) |
| 0x03 | Disassociation notification | reason (1): 1 parent wants the device to leave, 2 the device leaves |
| 0x04 | Data request | – |
| 0x05 | PAN identifier conflict notification | – |
| 0x06 | Orphan notification | – |
| 0x07 | Beacon request | – |
| 0x08 | Coordinator realignment | PAN (2), sender's short address (2), channel (1), assigned short address (2) |

- Capability bits: 0 alternate PAN coordinator, 1 device type (1 = full function),
  2 mains powered, 3 receiver on when idle, 6 security, 7 allocate address.
- Association status: 0 success, 1 PAN at capacity, 2 access denied.
- The assigned short address in a broadcast realignment is 0xFFFF. The channel page
  octet that a version-1 realignment appends is not sent, as the frame version is 0. A
  receiver shall accept a frame with or without it.
- A received command shorter than its row in the table is discarded.

### 3.5 Beacon

| Field | Octets | Sent value |
|---|---|---|
| Superframe specification | 2 | below |
| GTS specification | 1 | 0 |
| Pending address specification | 1 | 0 |
| Beacon payload | 15 | `macBeaconPayload` |

Superframe specification as a 16-bit value:

| Bits | Meaning | Sent value |
|---|---|---|
| 0–3 | beacon order | 15 |
| 4–7 | superframe order | 15 |
| 8–11 | final CAP slot | 15 |
| 12 | battery life extension | `macBattLifeExt` |
| 13 | reserved | 0 |
| 14 | PAN coordinator | 1 on a coordinator with `aps_designated_coordinator` set |
| 15 | association permit | `macAssociationPermit` |

The beacon payload is `zb_mac_beacon_payload_t`, defined by R22 table 3-71; the NWK
layer owns its content. The two reserved bits hold `long_uptime` and
`tc_connectivity`.

In received beacons the pending address specification holds the number of short
addresses in bits 0–2 and of extended addresses in bits 4–6. The lists (2 and 8
octets per entry) stand between it and the payload.

## 4. Receive filtering

### 4.1 `zb_macDataFilter(frame, len, needDrop, ackPkt)`

All roles, interrupt context. `len` includes the check sequence. Both outputs are 0 on
entry. The function sets `*needDrop` to a non-zero value to reject the frame, or
`*ackPkt` to 1 when it is an acknowledgement to be delivered. The non-zero value is a
reason code nobody evaluates. The return value is the address of the source address
field; the driver uses it only for an accepted data request that has a source address.
In other cases it may be NULL.

| Condition | Result |
|---|---|
| length impossible: below 5 or above 127 | reject, count `g_sysDiags.phyLengthError` |
| acknowledgement, 5 octets, while a sent frame waits for one | deliver as acknowledgement |
| any other acknowledgement | reject |
| frame type 4 to 7 | reject |
| security enabled bit set | reject |
| frame version 2 or 3 | reject |
| address mode 1 in either field | reject |
| `len` smaller than the header announced by the frame control field plus 2 | reject |
| beacon: low frame control octet not 0, a destination address present, or no source address | reject |
| other beacon | accept, whatever its PAN |
| data or command without destination address, at a PAN coordinator, with a source address and a source PAN equal to `macPANId` | accept |
| any other data or command without destination address | reject |
| destination PAN neither 0xFFFF nor `macPANId` | reject |
| short destination neither 0xFFFF nor `macShortAddress` | reject |
| extended destination not `macExtendedAddress` | reject |
| otherwise | accept |

Header fields shall not be read beyond `len`.

Notes:
- MAC-secured frames and frames with a reserved version are rejected whatever their type;
  version 1 is accepted, as R22 Annex D demands.
- A frame without destination address and with the PAN compression bit set carries no source
  PAN and is rejected.
- Inter-PAN and Green Power frames use destination PAN 0xFFFF and so pass.
- `macPromiscuousMode` has no effect.
- The filter ignores the scan state, so a unicast frame that arrives during a scan is
  acknowledged and then discarded (4.2).

### 4.2 Main context

- `hdr.rssi` receives the signal strength; link quality is `rf_getLqi(rssi)`.
- A frame without payload after the header is discarded.
- Scan state restricts what is processed: ED scan nothing; active scan only beacons;
  orphan scan only coordinator realignment.
- While an association response is awaited after a successful poll, all MAC commands
  except the association response are discarded.
- A frame without destination address is treated as sent to this device.
- `g_sysDiags.macRxBcast` counts frames to short address 0xFFFF, `macRxUcast` frames to
  any other short address.
- The MAC does not detect duplicates.
- Unknown commands are discarded. Every discarded frame releases its buffer.

### 4.3 Application hooks

**`mac_appIndCbRegister(cb)`** – all roles – stores the table in **`macAppIndCb`**. NULL,
the initial value, removes it; individual members may be NULL. `zb_macCbRegister` is the
public way to it. The hooks run in main context. TRUE continues normal processing, FALSE
discards the frame. A hook never takes over the buffer.

| Member | Called for | Argument |
|---|---|---|
| `macBeaconRcvCb` | each received beacon | first octet of the MAC frame |
| `macBeaconReqRcvCb` | each beacon request | first octet of the MAC frame |
| `macAssociationReqRcvCb` | each association request, parent roles | the finished `zb_mlme_associate_ind_t` |

## 5. Transmission

### 5.1 Queue

- One first-in first-out queue for all outgoing frames, `g_txQueue`, with
  `MAC_TX_QUEUE_SIZE` entries: 16 on ED, 32 in parent roles, a power of two. The
  application defines the storage; the size is taken from the variable.
- An entry records frame, length, sequence number, whether an acknowledgement is
  expected, the owning buffer, the indirect transaction if any, and later the result.
- One frame is on its way at a time. The next starts after the previous is confirmed.
- Queue full: the request fails with `MAC_STA_NO_RESOURCES`. Frame longer than 125
  octets without check sequence: `MAC_STA_FRAME_TOO_LONG`. Both reach the requester as
  the normal confirm of its primitive.

**`mac_trigger_tx(arg)`** – all roles. Starts the next queued frame if the transmitter is
idle, the queue is not empty and no post-poll receive window (7.2) is open; otherwise
does nothing. `arg` is ignored, so the function can be a task callback. Main context.

**`mac_getTrxState`** – all roles. Current `mac_txState_t`; `MAC_TX_IDLE` when nothing is
in progress.

**`tl_zbMacStateBusy`** – all roles. TRUE while a scan runs, the post-poll window is open, a
frame is in progress, the queue is not empty, or a joining device waits for the association
response with its receiver on (9.1). A scan means any type, energy scan included. Used to
refuse sleep.

### 5.2 Channel access

| Parameter | Attribute | Default |
|---|---|---|
| channel assessments per attempt | `macMaxCSMABackoffs`; 0 means exactly one | 4 |
| first back-off exponent | `macMinBE` | ED 0, parent roles 5 |
| largest exponent | `macMaxBE` | 8 |
| additional attempts | `macMaxFrameRetries` | 3 |

- The first assessment of an attempt is made at once, without random delay. Before each
  further one the MAC waits a random number of unit back-off periods, uniform in 0 to
  2^BE - 1, with the receiver on. BE starts at `macMinBE` and grows by one after every
  delay up to `macMaxBE`. A drawn delay of zero becomes 200 us.
- Channel clear: the frame is sent immediately. No other transmission may start between
  assessment and sending.
- All assessments busy: the attempt fails and counts against the retry budget that is
  shared with missing acknowledgements. A new attempt starts again with a fresh count of
  assessments and with `macMinBE`. When the budget is used up, the result is
  `MAC_STA_CHANNEL_ACCESS_FAILURE` and `g_sysDiags.macTxCcaFail` is incremented.
- The back-off timer cannot be started: report `SYS_EXCEPTTION_ZB_MAC_TX_TIMER` and treat
  the attempt as failed, so that the frame still gets its confirm.
- The CSMA bit in the transmit options has no effect; CSMA is always used.

### 5.3 Completion

| Event | Limit | Result |
|---|---|---|
| no transmit interrupt | 10 ms after start | `MAC_TX_ABORTED`, no retry; `TX_BUSY` cleared, receiver on, `macTxIrqTimeoutCnt` + 1 |
| sent, no acknowledgement requested | – | `MAC_SUCCESS` |
| matching acknowledgement | – | `MAC_SUCCESS`, or `MAC_STA_FRAME_PENDING` when its pending bit is set |
| no acknowledgement | 2000 us after the transmit interrupt | new attempt with fresh channel access, `macTxUcastRetry` + 1 |
| same, retries used up | – | `MAC_STA_NO_ACK`, `macTxUcastFail` + 1 |

- A frame is sent at most 1 + `macMaxFrameRetries` times. The count belongs to the frame
  and covers all its attempts, whatever made them fail.
- `MAC_STA_FRAME_PENDING` means delivered. Every consumer treats it as success; it adds
  that the peer holds data for this device.
- `hdr.rssi` is set to the strength of the acknowledgement, or to -110 after
  `MAC_STA_NO_ACK`.
- An event that arrives late, such as a timeout already queued when the acknowledgement
  comes, must not affect the next frame.
- `macAckWaitDuration` (84 symbols) is kept in the PIB but does not control the timer.

After each completed frame the receiver is switched off if `macRxOnWhenIdle` is 0, no scan
is active, no association response is awaited and no post-poll window opens. Otherwise it stays on.

## 6. Data service

### 6.1 MCPS-DATA.request

**`tl_zbMacMcpsDataRequestProc(buffer)`** – all roles, main context; callers use
`tl_zbMacMcpsDataRequest`. The NWK layer and the Green Power stub call it directly, not
through the queue. The buffer holds `zb_mscp_data_req_t`.

| Field | Use |
|---|---|
| `dstPanId`, `dstAddr` | destination |
| `srcAddr.addrMode` | mode only; the address itself comes from the PIB |
| `msdu`, `msduLength` | payload inside the same buffer, with room in front for the MAC header (up to 23 octets) and 2 octets behind |
| `msduHandle` | returned in the confirm |
| `txOptions` | bit 0 acknowledged, bit 2 indirect; others ignored |

- The header is built directly in front of the payload. PAN compression is used when both
  addresses are present and `dstPanId` equals `macPANId`; otherwise the source PAN is
  `macPANId`.
- Bit 2 in parent roles hands the frame to the indirect queue (section 8). On ED it is
  ignored.
- For short destinations `macTxBcast` (0xFFFF) or `macTxUcast` is counted, once per
  request.
- The MAC owns the buffer until the confirm. `hdr.macTxFifo` is 1 meanwhile and 0 before
  the confirm is posted.
- Exactly one confirm follows each request, always later in main context, never from
  within the call.

### 6.2 MCPS-DATA.confirm

`MAC_MCPS_DATA_CNF` with `zb_mscp_data_conf_t` in the request's buffer:

| Field | Content |
|---|---|
| `msduHandle` | from the request |
| `status` | 5.1, 5.3 or 8.2 |
| `msdu` | from the request; the NWK header there is still readable |
| `macDstAddr` | short destination, or 0xFFFE for an extended one |
| `rssi`, `lqi` | of the acknowledgement |
| `timestamp` | not provided |

Handle ranges: `GP_HANDLE_MIN` to `GP_HANDLE_TUNNELED_GPD_CMD` belong to Green Power. In
parent roles their confirm is not sent to the NWK layer; instead `cGp_dataCnf` is scheduled
with the handle and status in the buffer in the CGP-DATA.confirm structure. Handles from
0xC0 are used inside the NWK layer. Frames the MAC creates itself shall not be confused with
data frames, whatever handle the upper layer uses.

### 6.3 MCPS-DATA.indication

`MAC_MCPS_DATA_IND` with `zb_mscp_data_ind_t` in the receive buffer: payload address and
length without header and check sequence, both addresses with modes, both PAN identifiers,
sequence number, link quality, timestamp. `hdr.rssi` holds the signal strength. With PAN
compression `srcPanId` equals `dstPanId`. Without destination address the destination mode is
`ZB_ADDR_NO_ADDR` and `dstPanId` equals `srcPanId`. The payload stays in place.

On a device with `macRxOnWhenIdle` 0, `hdr.pending` is 1 when the frame pending bit was set in
the frame: the NWK layer then polls again.

If the queue to the NWK layer is full, the frame is lost.

## 7. Polling (child side)

### 7.1 MLME-POLL

Request `MAC_MLME_POLL_REQ` with `mac_mlme_poll_req_t`. The MAC sends a data request command to
the given address, with an acknowledgement request. The PAN is `macPANId`; `coordPanId`
of the request is ignored. The source is `macShortAddress` when it is at most 0xFFFD, otherwise the extended address.

Confirm `MAC_MLME_POLL_CNF` in the same buffer, as soon as the command is completed and not after
the data has arrived:

| Status | Meaning |
|---|---|
| `MAC_STA_FRAME_PENDING` | parent has data; the receive window is open |
| `MAC_STA_NO_DATA` | acknowledged, nothing pending |
| `MAC_STA_NO_ACK`, `MAC_STA_CHANNEL_ACCESS_FAILURE`, `MAC_TX_ABORTED`, `MAC_STA_NO_RESOURCES` | command not delivered |

The data itself arrives as MCPS-DATA.indication. If none arrives there is no further primitive. The
NWK layer of routers and coordinators has no use for the confirm and shall release it.

### 7.2 Receive window

When the acknowledgement of a data request has the pending bit set, the receiver stays on for
`macMaxFrameTotalWaitTime` symbols, even with `macRxOnWhenIdle` 0. During the window
`g_zbMacCtx.indirectData` is 1 and no queued frame is started. At its end the receiver is switched off
if `macRxOnWhenIdle` is 0, and transmission resumes. The window is kept to its end: received data does
not shorten it. Only an association response accepted by 9.1 ends it early.

`macMaxFrameTotalWaitTime` is computed at cold start from the back-off attributes. The default ED
configuration shall give 4736 symbols, about 75 ms. With N = `macMaxCSMABackoffs`, m = the smaller of N
and `macMaxBE` - `macMinBE`, and S = the sum of 2^(`macMinBE` + k) for k from 0 to m - 1, plus
(N - m) x (2^`macMaxBE` - 1), the value is 296 x (1 + S) symbols. 296 symbols is the duration of the longest
frame (`ZB_PHY_MAX_FRAME_DURATION`). The result shall be limited to 0xFFFF, which the defaults of parent
roles reach; they do not use it. The standard multiplies S by 20 symbols instead; the longer window is kept.

## 8. Indirect transmission (parent side)

Roles R and C.

### 8.1 Transactions

A transaction holds one complete frame for one child, identified by address mode and address. It is
created by a data request with the indirect option, by an association response, or by an indirect
disassociation.

- At most `ZB_MAC_PENDING_TRANS_QUEUE_SIZE` (6) exist at once. When there are more, or memory is short,
  the request fails with `MAC_STA_TRANSACTION_OVERFLOW`.
- A child gets its frames in the order they were queued.
- A frame queued under an extended address is given only to a poll with that extended address; the same
  holds for short addresses. The MAC does not translate between them.

### 8.2 Life of a transaction

| State | Event | Next |
|---|---|---|
| waiting | poll from its child, seen in the interrupt | announced |
| announced | the poll is processed in main context | sending |
| announced | transmit queue full | waiting |
| sending | delivered (`MAC_SUCCESS` or `MAC_STA_FRAME_PENDING`) | confirmed, removed |
| sending | failed, not yet expired | waiting, for the next poll; no confirm |
| sending | failed, expired meanwhile | confirmed with that failure, removed |
| waiting, announced | expired | confirmed with `MAC_STA_TRANSACTION_EXPIRED`, removed |

- One poll releases one frame, sent directly to the transmit queue with the normal rules of section 5.
- The frame pending bit of the frame is 1 if the child has more than one transaction when the frame is
  released, else 0, also for a frame sent again.
- Life time: `macTransactionPersistenceTime` (500) times 15.36 ms, in whole seconds, that is 7 s, plus
  `ZB_MAC_EXT_EXPEIRY_CNT` (0) seconds. It is counted by the one-second service, so expiry comes 7 to 8 s
  after queuing.
- The confirm is that of the primitive that created the transaction.

### 8.3 Interrupt side

**`tl_zbMacPendingDataCheck(addrMode, address, send)`** – roles R and C, interrupt context, in RAM.
`addrMode` is 2 or 3; `address` points into the received frame. Returns `MAC_SUCCESS` if a transaction for
exactly this address can be sent now, any other value (observed `MAC_STA_OUT_OF_CAP`) if not. With `send`
non-zero, as the driver always passes, the oldest such transaction becomes "announced" and is the one sent
when the poll is processed. With 0 the answer is the same but nothing changes. While a transaction for the
address is being sent the answer is negative, so that the order of 8.1 is kept. The queue may be changed in main
context at any moment; that code shall exclude the interrupt.

The answer decides the pending bit in the acknowledgement. A child that sees 0 may sleep at once, so a frame
queued after that waits for the next poll. R22 D.8.2.3 wants a frame queued during MLME-POLL.indication to
affect that acknowledgement; this is not possible with this driver, which acknowledges first.

### 8.4 MLME-POLL.indication

`MAC_MLME_POLL_IND` with `mac_mlme_poll_ind_t`, in the receive buffer: posted for every received data request
command, with address mode and address of the child, whether or not data was sent. The fields shall be
written through the structure type. The NWK layer uses it for child keep-alive and to tell an unknown child to
leave. On ED a received data request is discarded.

## 9. Association

### 9.1 Child side, all roles

Request `MAC_MLME_ASSOCIATE_REQ` with `zb_mlme_associate_req_t`. Before posting, the NWK layer has set
`macPANId` to the chosen PAN and `macRxOnWhenIdle`; the poll and the filter depend on the first.

| Step | On success | On failure, confirm status |
|---|---|---|
| Start | tune to `logicalChannel`, send the association request to `coordPanId` and `coordAddress` | `MAC_STA_TX_ACTIVE` if an association is already running, the MAC's own frame buffer is occupied or the transmit queue is full. A running association is not disturbed |
| Request acknowledged | wait `macResponseWaitTime` | transmission status |
| Wait over | send a data request to the same address, source extended | `MAC_STA_NO_RESOURCES` without a buffer |
| Poll acknowledged, with or without pending bit | wait for the response, at most `macResponseWaitTime` more | transmission status |
| Response received | stop timers, end the receive window | – |
| Response timeout | – | `MAC_STA_NO_DATA` |

`macResponseWaitTime` is 32 base superframe durations, 491 ms.

- The response is accepted at any time while a request is outstanding. It can be processed before the poll's
  own completion. Without an outstanding request it is discarded.
- `macShortAddress` is set to the received short address.
- Confirm `MAC_MLME_ASSOCIATE_CNF` with `zb_mlme_associate_conf_t`: status from the response, short address,
  `parentAddress` = extended source address of the response. On a local failure the short address is 0xFFFF and
  the parent address zero.
- Exactly one confirm follows each request. The other buffer involved is released.
- `macCoordShortAddress` and `macCoordExtendedAddress` are then set by the NWK layer.
- The wait for a response is visible as `ZB_MAC_STATE_INDIRECT_DATA` in `g_zbMacCtx.status`.

### 9.2 Parent side, roles R and C

- An association request command is reported as `MAC_MLME_ASSOCIATE_IND` with `zb_mlme_associate_ind_t`:
  extended address, capability information, link quality. A request without extended source address is
  discarded. `macAssociationReqRcvCb` may veto it.
- The MAC does not check `macAssociationPermit` on receipt: it reports every request, and the NWK layer shall
  decide whether to answer.
- Response `MAC_MLME_ASSOCIATE_RES` with `zb_mlme_associate_resp_t`. The frame is queued as an indirect
  transaction for the extended address.
- `MAC_MLME_COMM_STATUS_IND` reports the outcome in the same buffer: `srcAddr` own extended address, `dstAddr`
  the child's extended address, `panId` = `macPANId`, `isAssoc` TRUE, `status` from 8.2, or
  `MAC_STA_TRANSACTION_OVERFLOW` at once.
- While `g_zbNwkCtx.joined_pro` is set (a router that joined a stack profile 1 network as an end device), the
  response is dropped and its buffer released.

### 9.3 Disassociation

Zigbee does not use it; Zigbee leave is a NWK command. The primitives exist:
- `MAC_MLME_DISASSOCIATE_REQ`: `devPanId` must be `macPANId`. On ED and R the address must be that of the
  parent. Otherwise the confirm has `MAC_STA_INVALID_PARAMETER`. The notification requests an acknowledgement. A
  coordinator may send it indirectly (`txIndirect`); other roles ignore that field. The confirm
  `MAC_MLME_DISASSOCIATE_CNF` (`zb_mlme_disassociate_conf_t`) repeats PAN and address and carries the
  transmission status.
- A received notification gives `MAC_MLME_DISASSOCIATE_IND` with extended source address and reason; without
  extended source address it is discarded.
- The NWK layer does nothing with either message but shall release the buffer.

## 10. Scan

Request `MAC_MLME_SCAN_REQ` with `zb_mac_mlme_scan_req_t`; confirm `MAC_MLME_SCAN_CNF` with
`zb_mac_mlme_scan_conf_t` in the same buffer.

| Type | Action per channel | Time per channel |
|---|---|---|
| `ED_SCAN` | energy measurement with `rf_startEDScan` / `rf_stopEDScan` | (2^n + 1) x 15.36 ms |
| `ACTIVE_SCAN` | send a beacon request, collect beacons | (2^n + 1) x 15.36 ms |
| `ORPHAN_SCAN` | send an orphan notification, wait for realignment | `macResponseWaitTime`, 491 ms |

n is `scanDuration`, 0 to 7; 3 gives 138 ms, the value R22 recommends.

- Channels set in `scanChannels` are visited in ascending order. Bits outside 11 to 26 are ignored.
- Refused at once, with the scan type repeated in the confirm:
  - `scanDuration` above 7, or passive or unknown type: `MAC_STA_INVALID_PARAMETER`;
  - another scan running: `MAC_STA_IN_SCAN_DOING`; the running scan is not disturbed.
- No valid channel in the request: the confirm comes at once, with the status for an empty result (ED:
  `MAC_SUCCESS`) and list size 0.
- `g_zbMacCtx.status` shows the scan type while it runs and `ZB_MAC_STATE_NORMAL` afterwards.
- The receiver is on during the whole scan.
- In an active and an orphan scan the time per channel counts from the end of the transmission of the
  command, not from its request: channel access and the frame itself do not shorten it. Beacons and a
  realignment that arrive before that end count too.
- If the MAC cannot send its command on a channel (no frame buffer, channel access failure, no transmit
  interrupt), it still listens for the full time, counted from the failure.
- A completion of the command that does not come does not stop the scan: the MAC gives up waiting after
  1 s and listens for the full time. A frame still in progress delays the change of channel by at most
  1000 retries of 1 ms.
- Beacon requests and orphan notifications are broadcast without acknowledgement, with CSMA.
- At the end the channel and radio state from before the scan are restored, then the result is available to the
  NWK layer. This also applies after a successful orphan scan. The channel on which the parent answered is then
  the highest requested channel not contained in `unscannedChannels`.

Confirm:

| Type | `status` | `resultListSize` | List |
|---|---|---|---|
| ED | `MAC_SUCCESS` | channels measured | `energyDetectList`, one octet per channel visited, in order; 0 to 255 as from `rf_stopEDScan` |
| Active | `MAC_SUCCESS` if at least one beacon was accepted, else `MAC_STA_NO_BEACON` | beacons accepted | not filled |
| Orphan | `MAC_SUCCESS` after a valid realignment, else `MAC_STA_NO_BEACON` | 0 | – |

`unscannedChannels` holds the requested channels not visited. PAN descriptors are never returned in the
confirm; they come as beacon notifications during the scan.

NWK users: network discovery and rejoin (active), formation (ED, then active), direct join (orphan), energy scan
for network management (ED).

The MAC shall also offer the NWK layer a service outside a scan: send a single beacon request on the current
channel. The NWK layer uses it to verify a PAN identifier conflict. It takes no parameters, needs no packet buffer
from the caller, gives no confirm and does not change `g_zbMacCtx.status`. If the MAC's own frame buffer is occupied
or the queue is full, nothing is sent; the caller repeats its check anyway. Beacons that follow are reported as in
11.1.

## 11. Beacons

### 11.1 Received beacons, all roles

- Accepted: beacon order and superframe order both 15, final CAP slot 15, GTS specification 0, and at least 15
  payload octets after the pending address lists. All others are discarded and not counted.
- `MAC_MLME_BEACON_NOTIFY_IND` with `zb_mlme_beacon_notify_ind_t`: source PAN, superframe specification, source
  address and mode, channel the radio was tuned to, link quality, BSN, `psdu` and `psduLength` (15). `pAddrList` is
  NULL; timestamp and security fields are not provided. `psdu` points into the same buffer and stays valid as long as
  the buffer is held. The structure can overlap the received frame (common.md 3.3), so values still needed from the frame
  must not be overwritten before use. A beacon of legal length is never lost for that reason.
- Accepted beacons are reported also outside a scan; routers use them to detect PAN identifier conflicts.
- With `macAutoRequest` non-zero, beacons are only counted for the scan result and not reported. The default is 0.
- The MAC does not interpret the NWK beacon payload.

### 11.2 Answering beacon requests, roles R and C

A beacon is sent when all of these hold:
- the device is joined (`g_zbNwkCtx.joined`) and `joined_pro` is 0;
- the link quality of the request is at least `NWK_NEIGHBORTBL_ADD_LQITHRESHOLD` (default 0x45);
- the device type bit in the NIB capability information is set;
- `macBeaconPayloadLength` is not 0;
- no beacon is already waiting to be sent. One beacon answers all requests received meanwhile.

Just before building it the MAC asks the NWK layer to bring `macBeaconPayload` and its length up to date.

The beacon is delayed by a random time of 1 to 21 ms, uniformly chosen, to spread the answers of neighbouring routers. It
is then sent with CSMA. If sending fails it is built again; at
most 3 beacons are tried per request.

## 12. Orphan handling

### 12.1 Child, all roles

During an orphan scan a realignment command is valid if its PAN identifier equals `macPANId`, its channel equals the
channel being scanned and its assigned short address equals `macShortAddress`. The MAC then sets
`macCoordShortAddress` from the command and `macCoordExtendedAddress` from the source address (zero if that is not
extended), and the scan ends with success at the end of the current channel. Outside an orphan scan realignment
commands are ignored.

### 12.2 Parent

- An orphan notification with an extended source address gives `MAC_MLME_ORPHAN_IND` with that address; any other is
  discarded. An end device may discard it always; its NWK layer releases the indication.
- The NWK layer answers with `MAC_MLME_ORPHAN_RES` (`mac_mlme_orphan_resp_t`) if it knows the child, otherwise it
  releases the buffer. With `associated` FALSE nothing is sent and the buffer is released.
- The MAC sends a realignment to the orphan, with acknowledgement: `macPANId`, own short address, current channel, the
  child's short address.
- Result: `MAC_MLME_COMM_STATUS_IND` with `isAssoc` FALSE. `srcAddr` holds the orphan's extended address and `dstAddr`
  its short address; the NWK layer finds the child by `dstAddr`. `panId` is `macPANId`. A failure is reported in the same
  way with its status; the NWK layer then releases the buffer.

## 13. Management primitives

**MLME-START** – `MAC_MLME_START_REQ`, `zb_mac_mlme_start_req_t`.
- `MAC_STA_INVALID_PARAMETER`: beacon order above 15, or superframe order above beacon order and not 15, or
  `joined_pro` set.
- `MAC_STA_NO_SHORT_ADDRESS`: `macShortAddress` is 0xFFFF.
- With `coordRealignment` set, parent roles first broadcast a realignment with the new PAN and channel, on the old
  channel and with the old PAN as source. If it cannot be queued: `MAC_STA_CHANNEL_ACCESS_FAILURE`. If its transmission
  fails, that status is returned and nothing changes.
- On success `macBeaconOrder`, `macSuperframeOrder` (15 when the beacon order is 15), `macPANId`, page and channel take
  the requested values and the receiver is on.
- `startTime`, `panCoordinator`, `batteryLifeExt` and the security fields are ignored. An end device ignores
  `coordRealignment`.
- Confirm `MAC_MLME_START_CNF` with the status. Used for formation, router start and change of PAN identifier.

**MLME-RESET** – `MAC_MLME_RESET_REQ` is answered with `MAC_MLME_RESET_CNF`, `MAC_SUCCESS`. The PIB is not changed,
whatever `setAsDefault` says: the NWK layer relies on that and passes a non-zero value there.

**MLME-SYNC-LOSS** – on a coordinator, a received PAN identifier conflict notification gives `MAC_MLME_SYNC_LOSS_IND` with
reason `ZB_SYNC_LOSS_REASON_PAN_ID_CONFLICT`, `macPANId`, channel and page. The NWK layer only releases it. The stack does
not send the notification: Zigbee reports conflicts with NWK commands.

**`tl_zbMacInit(coldReset)`** – all roles, once at start with interrupts still disabled, after packet buffers and queues.
- Non-zero: the PIB is set to `macPibDefault`; the extended address is obtained with `generateIEEEAddr()`; DSN and BSN are
  random; `macMaxBE` is raised to `macMinBE` if lower; 7.2 is computed.
- Zero: the PIB already holds the values restored from non-volatile memory.
- Both: the channel in the PIB is set, transmitter and radio are initialised, association permit becomes 0, and one packet
  buffer is reserved for the MAC's own frames.
- Afterwards the MAC is idle, `g_zbMacCtx.status` is `ZB_MAC_STATE_NORMAL`, and the receiver is off until a scan, a
  transmission or MLME-START switches it on.

**`tl_zbMacReset`** – all roles. PIB as after a cold `tl_zbMacInit`, but the radio is not initialised again and no buffer is
reserved. For return to factory-new state. It does not cancel a scan or transmission in progress.

**`tl_zbMacChannelSet(channel)`** – all roles; `ZB_TRANSCEIVER_SET_CHANNEL`. Tunes the radio and records the channel in
`g_zbMacCtx.curChannel`. The driver updates `phyChannelCur`. A channel outside 11 to 26 changes nothing.

**`tl_zbMacTaskProc`** – all roles, once per main-loop pass. Handles at most one message from `TL_Q_NWK2MAC` and the MAC's own
due timeouts: 10 ms transmit guard, 2 ms acknowledgement wait, receive window. These must also work when the main loop is a few
milliseconds late: an acknowledgement received in time is valid even if the timeout is noticed first. A message with unknown or
unsupported primitive is released.

## 14. Shared data

### 14.1 `g_zbMacCtx` (`tl_zb_mac_ctx_t`, defined by this module)

| Field | Meaning | Writers |
|---|---|---|
| `status` | `ZB_MAC_STATE_*` | MAC |
| `curChannel` | operating channel; used for realignment and PAN change | MAC; touchlink code writes it directly |
| `beaconTriesNum` | remaining tries for the current beacon | MAC |
| `txRawDataBuf` | reserved packet buffer for frames the MAC creates; `hdr.active` is 1 while occupied. Never returned to the pool | MAC |
| `indirectData` | 1 while the receive window of 7.2 is open | MAC |
| `warmStart` | not used | – |

### 14.2 PIB (`g_zbMacPib`)

Part of `g_zbInfo`, saved in non-volatile memory by stack initialisation. Upper layers and applications write it directly or through
`tl_zbMacAttrSet` (open source); the MAC reads the current value whenever it needs it and keeps no copies.

| Field | Default | Used for | Written by |
|---|---|---|---|
| `extAddress` | from flash | filter, source address | platform |
| `shortAddress` | 0xFFFF | filter, source address | NWK, MAC on association |
| `panId` | 0xFFFF | filter, headers | NWK, MAC on start |
| `coordShortAddress`, `coordExtAddress` | 0xFFFF, zero | parent address | NWK, MAC on orphan scan |
| `phyChannelCur` | `DEFAULT_CHANNEL` | radio channel | radio driver, MAC |
| `associationPermit` | 0 | beacon | NWK; MAC clears it at start |
| `beaconPayload`, `beaconPayloadLen` | empty | beacon | NWK |
| `beaconOrder`, `superframeOrder` | 15, 0 | stored; MLME-START makes them 15 and 15. A beacon always carries 15 and 15 | MAC |
| `rxOnWhenIdle` | parent roles 1, ED configured | receiver control, `hdr.pending` | NWK |
| `minBe`, `maxBe`, `maxCsmaBackoffs`, `frameRetryNum` | 5.2 | transmission | application |
| `respWaitTime` | 32 | association, orphan scan | application |
| `transactionPersistenceTime` | 500 | indirect life time | application |
| `frameTotalWaitTime` | computed | receive window | MAC at cold start |
| `seqNum`, `beaconSeqNum` | random | sequence numbers | MAC |
| `autoReq` | 0 | 11.1 | application |
| `battLifeExt` | 0 | beacon | application |
| others | – | stored only | – |

### 14.3 Messages to the NWK layer

The handlers below are declared in `nwk.h` and belong to the NWK module; the MAC only posts the message to `TL_Q_MAC2NWK`. The receiver owns
the buffer.

| Primitive | Handler | Roles of the handler |
|---|---|---|
| `MAC_MCPS_DATA_CNF` | `tl_zbMacMcpsDataConfirmHandler` | ED R C |
| `MAC_MCPS_DATA_IND` | `tl_zbMacMcpsDataIndicationHandler` | ED R C |
| `MAC_MLME_ASSOCIATE_CNF` | `tl_zbMacMlmeAssociateConfirmHandler` | ED R C |
| `MAC_MLME_ASSOCIATE_IND` | `tl_zbMacMlmeAssociateIndicationHandler` | R C |
| `MAC_MLME_BEACON_NOTIFY_IND` | `tl_zbMacMlmeBeaconNotifyIndicationHandler` | ED R C |
| `MAC_MLME_COMM_STATUS_IND` | `tl_zbMacMlmeCommStatusIndicationHandler` | R C |
| `MAC_MLME_ORPHAN_IND` | `tl_zbMacMlmeOrphanIndicationHandler` | ED R C |
| `MAC_MLME_POLL_CNF` | `tl_zbMacMlmePollConfirmHandler` | ED |
| `MAC_MLME_POLL_IND` | `tl_zbMacMlmePollIndicationHandler` | ED R C |
| `MAC_MLME_RESET_CNF` | `tl_zbMacMlmeResetConfirmHandler` | ED R C |
| `MAC_MLME_SCAN_CNF` | `tl_zbMacMlmeScanConfirmHandler` | ED R C |
| `MAC_MLME_START_CNF` | `tl_zbMacMlmeStartConfirmHandler` | ED R C |
| `MAC_MLME_SYNC_LOSS_IND` | `tl_zbMacMlmeSyncLossIndicationHandler` | ED R C |

## 15. Requirements by topic

| Topic | Requirement |
|---|---|
| random delay before the first channel assessment | none, as observed |
| number of assessments | `macMaxCSMABackoffs`, as observed; one when it is 0 |
| busy channel consumes frame retries | yes, as observed |
| random range | 0 to 2^BE - 1, standard |
| CSMA option in the request | ignored, CSMA always used |
| PAN in a poll | `macPANId`, as observed |
| receive window after a poll | kept to its end, as observed |
| total wait time | limited to 0xFFFF |
| association permit | decided by the NWK layer, as observed |
| orphan response with `associated` FALSE | nothing is sent, standard |
| communication status after an orphan response | carries the orphan's extended address as source, as observed |
| beacon sequence number | `macBSN`, standard |
| realignment command | 8 octets without page, frame version 0 (R22 Annex D) |
| frames with security, reserved version or reserved address mode | rejected, standard |
| data and commands without destination address | accepted by a PAN coordinator when the source PAN matches, standard and R22 Annex D |
| association response | accepted at any time while a request is outstanding |
| failed realignment to an orphan | reported with its status |
| scan or association wait and sleep | both refuse sleep |
| longest frame | 125 octets without check sequence |
| `scanDuration` | at most 7, as observed |
| radio wait times | constants of 5.3, as observed |

## 16. External symbols of this module

T = function, B = zero-initialised data, C = common data (an uninitialised global definition compiled with
`-fcommon`; zero at start). The signature is the one in the named SDK header.

| Symbol | Type | Roles | Declared in | Section |
|---|---|---|---|---|
| `g_zbMacCtx` | C | ED R C | `tl_zb_mac.h` | 14.1 |
| `mac_appIndCbRegister` | T | ED R C | `tl_zb_mac.h` | 4.3 |
| `mac_getTrxState` | T | ED R C | `mac_trx_api.h` | 5.1 |
| `mac_trigger_tx` | T | ED R C | `mac_trx_api.h` | 5.1 |
| `mac_trxInit` | T | ED R C | `mac_trx_api.h` | 2.2 |
| `macAppIndCb` | B | ED R C | `tl_zb_mac.h` | 4.3 |
| `tl_zbMacChannelSet` | T | ED R C | `tl_zb_mac.h` | 13 |
| `tl_zbMacHdrSize` | T | ED R C | `mac_trx_api.h` | 2.1 |
| `tl_zbMacInit` | T | ED R C | `tl_zb_mac.h` | 13 |
| `tl_zbMacMcpsDataRequestProc` | T | ED R C | `tl_zb_mac.h` | 6.1 |
| `tl_zbMacPendingDataCheck` | T | R C | no header; see below | 8.3 |
| `tl_zbMacReset` | T | ED R C | `tl_zb_mac.h` | 13 |
| `tl_zbMacStateBusy` | T | ED R C | `mac_trx_api.h` | 5.1 |
| `tl_zbMacTaskProc` | T | ED R C | `tl_zb_mac.h` | 13 |
| `zb_macDataFilter` | T | ED R C | `mac_trx_api.h` | 4.1 |
| `zb_macDataRecvHandler` | T | ED R C | `mac_trx_api.h` | 2.1 |
| `zb_macDataSendHandler` | T | ED R C | `mac_trx_api.h` | 2.2 |

`tl_zbMacPendingDataCheck` is declared only inside the open radio driver: it returns `u8` and takes `u8` (address mode),
`u8 *` (address) and `u8` (send), in that order.

The confirm and indication handlers of 14.3 belong to the NWK module, `zb_macCbRegister` to the application interface.
`tl_zbMacAttrSet`, `tl_zbMacAttrGet`, `generateIEEEAddr`, `macPibDefault`, `g_txQueue` and `MAC_TX_QUEUE_SIZE` come from the
open SDK sources and shall not be defined by the library.
