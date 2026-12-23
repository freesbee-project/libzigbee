# NWK frames, transmission and reception

Sources
- SDK headers: `nwk.h`, `tl_zb_mac.h`, `aps_stackUse.h`, `cGP_stub.h`, `zb_buffer.h`.
- Standard: R22 3.2.1, 3.3, 3.4, 3.6.2, 3.6.3.3, 3.6.10.
- Observed behaviour: Zephyr port, older library.

Marks and terms: see `nwk.md`. All multi-octet fields are little-endian. Offsets of command payloads count from the command identifier at offset 0.

## 1. Header

### 1.1 Format (3.3.1)

| Field | Size | Present |
|---|---|---|
| frame control | 2 | always |
| destination address | 2 | always, except inter-PAN |
| source address | 2 | same |
| radius | 1 | same |
| sequence number | 1 | same |
| destination IEEE address | 8 | control bit 11 |
| source IEEE address | 8 | control bit 12 |
| multicast control | 1 | control bit 8 |
| relay count, relay index, relay list | 1 + 1 + 2n | control bit 10 |
| auxiliary security header | 14 | control bit 9 |

| Frame control bits | Meaning |
|---|---|
| 0-1 | type: 0 data, 1 command, 3 inter-PAN |
| 2-5 | protocol version: 2 |
| 6-7 | discover route: 0 suppress, 1 enable |
| 8 | multicast |
| 9 | security |
| 10 | source route |
| 11, 12 | destination IEEE, source IEEE present |
| 13 | end device initiator |
| 14-15 | reserved, sent as 0, ignored on receipt but kept in the parsed value |

Multicast control: bits 0-1 mode (0 non-member, 1 member), bits 2-4 non-member radius, bits 5-7 maximum non-member radius.

An inter-PAN frame has a header of the frame control only.

### 1.2 Functions (all roles)

| Function | Contract |
|---|---|
| `getNwkHdrSize(pNwkHdr)` | Header size in octets for the options set in `frameControl` and `srcRouteSubframe.relayCnt`, including 14 octets when security is set |
| `nwkHdrParse(pNwkHdr, msdu)` | Fill `nwk_hdr_t` from a frame; returns and stores in `frameHdrLen` the header size, including the auxiliary header when security is set. `relayList` points into the frame, so it is valid only while the frame is. Absent IEEE addresses are not written |
| `nwkHdrBuilder(buf, pNwkHdr)` | Write the header, without the auxiliary header, at `buf`; returns the address after the last octet written. The caller leaves room for the auxiliary header, which security fills |

`nwkHdrParse` has no length argument. Before trusting the result the receiver must check that the frame is longer than the header, including the relay list and auxiliary header.

## 2. Common rules for NWK commands

- Type 1, version 2, discover route 0 unless noted, not multicast.
- Source IEEE address present (3.6.1.9.1). Destination IEEE address present in a unicast when known, unless noted.
- Radius 2 × `maxDepth` unless noted. New sequence number from the NIB.
- Secured when the security level is not 0, all frames are to be secured, and a network key exists. Exceptions: rejoin commands (3.7, 3.8).
- An end device whose `parentInfo` is not 0 sets the end device initiator bit (3.3.1.1.9). Since `parentInfo` is 0 during a join or rejoin, a rejoin request does not carry it.
- Handle: the `nwk_internal_handle_t` value of the command. Handles from 0xC0 up belong to NWK and never reach APS.
- MAC acknowledgement is requested for unicast, never for MAC broadcast.
- On receipt, a payload shorter than the format below, or a count that exceeds the remaining length, makes the frame malformed: drop it, free the buffer, increase the validation drop counter. [OBS] the older behaviour did not check lengths.
- Unknown command identifier: drop.

## 3. Commands

| Id | Command | Sent by | Processed by |
|---|---|---|---|
| 0x01 | route request | router role | router role |
| 0x02 | route reply | router role | router role |
| 0x03 | network status | router role | all |
| 0x04 | leave | all | all |
| 0x05 | route record | router role | router role |
| 0x06 | rejoin request | all | router role |
| 0x07 | rejoin response | router role | all |
| 0x08 | link status | router role | router role |
| 0x09 | network report | router role | network manager |
| 0x0A | network update | network manager | all |
| 0x0B | end device timeout request | ED | router role |
| 0x0C | end device timeout response | router role | ED |

### 3.1 Route request (3.4.1)

NWK destination 0xFFFC, MAC destination 0xFFFF.

| Offset | Size | Field |
|---|---|---|
| 1 | 1 | options: bits 3-4 many-to-one (0 no, 1 with route record table, 2 without), bit 5 destination IEEE present, bit 6 multicast |
| 2 | 1 | route request identifier |
| 3 | 2 | destination address or group; 0xFFFC for many-to-one |
| 5 | 1 | path cost |
| 6 | 0/8 | destination IEEE address |

### 3.2 Route reply (3.4.2)

Unicast to the next hop: the NWK destination equals the MAC destination. Every hop makes a new frame with its own source address and sequence number.

| Offset | Size | Field |
|---|---|---|
| 1 | 1 | options: bit 4 originator IEEE present, bit 5 responder IEEE present, bit 6 multicast |
| 2 | 1 | route request identifier |
| 3 | 2 | originator address |
| 5 | 2 | responder address |
| 7 | 1 | path cost |
| 8 | 0/8 | originator IEEE address |
| +0/8 | 0/8 | responder IEEE address |

### 3.3 Network status (3.4.3)

| Offset | Size | Field |
|---|---|---|
| 1 | 1 | status, `nwk_statusCode_t` |
| 2 | 2 | address concerned |

The address is always sent. A received frame without it is accepted only for codes that need none, otherwise malformed.

`tl_zbNwkSendNwkStatusCmd(arg, pNwkHdr, pNwkStatus, handle)` (router role) sends such a frame. `arg` is a buffer it takes over; `pNwkHdr` is a complete header including `frameHdrLen`; `pNwkStatus` holds the command id and the network status member. A broadcast destination follows the broadcast rules, a unicast one is routed. The header and command structures are only read during the call.

### 3.4 Leave (3.4.4)

Radius 1.

| Offset | Size | Field |
|---|---|---|
| 1 | 1 | options: bit 5 rejoin, bit 6 request, bit 7 remove children |

### 3.5 Route record (3.4.5)

| Offset | Size | Field |
|---|---|---|
| 1 | 1 | relay count n |
| 2 | 2n | relay addresses, the one nearest to the originator first |

The NWK source is the device the route leads to, which is the end-device child when a parent sends on its behalf. The source route bit is 0.

### 3.6 Rejoin request (3.4.6)

Radius 1.

| Offset | Size | Field |
|---|---|---|
| 1 | 1 | capability information, `capability_info_t` |

### 3.7 Security of the rejoin request

Secured when a network key exists and `aps_use_insecure_join` is 0; otherwise sent unsecured (trust center rejoin).

### 3.8 Rejoin response (3.4.7)

Radius 1, both IEEE addresses present, security as in the request it answers. An unsolicited response is secured by the common rule.

| Offset | Size | Field |
|---|---|---|
| 1 | 2 | network address for the device; 0xFFFF on refusal |
| 3 | 1 | status: 0 success, 1 PAN at capacity, 2 access denied |

### 3.9 Link status (3.4.8)

NWK destination 0xFFFC, MAC destination 0xFFFF, radius 1, no destination IEEE address.

| Offset | Size | Field |
|---|---|---|
| 1 | 1 | options: bits 0-4 entry count n, bit 5 first frame, bit 6 last frame |
| 2 | 3n | entries: address (2), costs (1): bits 0-2 incoming, bits 4-6 outgoing |

### 3.10 Network report (3.4.9)

| Offset | Size | Field |
|---|---|---|
| 1 | 1 | options: bits 0-4 count n, bits 5-7 type, 0 = PAN ID conflict |
| 2 | 8 | extended PAN ID |
| 10 | 2n | PAN IDs heard |

### 3.11 Network update (3.4.10)

NWK destination 0xFFFF, no destination IEEE address.

| Offset | Size | Field |
|---|---|---|
| 1 | 1 | options: bits 0-4 count, 1; bits 5-7 type, 0 = PAN ID update |
| 2 | 8 | extended PAN ID |
| 10 | 1 | update id |
| 11 | 2 | new PAN ID |

### 3.12 End device timeout request and response (3.4.11, 3.4.12)

Radius 1, both IEEE addresses present.

| Command | Offset 1 | Offset 2 |
|---|---|---|
| request 0x0B | `reqTimeoutEnum_t`, 0-14 | end device configuration, 0 |
| response 0x0C | 0 success, 1 incorrect value | parent information, `keepaliveSupportBit_t` |

Timeout values: 0 is 10 s, n from 1 to 14 is 2^n minutes.

Link power delta (0x0D) is not supported and is dropped as unknown.

## 4. NLDE-DATA (3.2.1)

### 4.1 Request

| `nlde_data_req_t` field | Use |
|---|---|
| `addrMode` | `ZB_ADDR_16BIT_DEV_OR_BROADCAST` unicast or broadcast; `ZB_ADDR_16BIT_MULTICAST` group. For an inter-PAN frame see 4.4 |
| `dstAddr`, `ieeAddr` | destination; the IEEE address only for inter-PAN |
| `radius` | 0 means 2 × `maxDepth` |
| `nonmemberRadius` | group only, 0-7, copied to both radius fields of the multicast control |
| `discoverRoute` | copied to the header, forced to 0 for broadcast |
| `securityEnable` | secure if the security level is not 0 |
| `ndsuHandle` | returned in the confirm |
| `nsdu`, `nsduLen` | payload inside the same buffer with room for the NWK header before it |
| `useAlias`, `aliasSrcAddr`, `aliasSeqNum` | replace own source address and sequence number (GP) |
| `unicastSkipRouting` | send to the destination as MAC next hop without consulting tables |

Header choices: the source IEEE address is included when `NWK_HEADER_SRC_IEEE_INCLUDE` is TRUE; the end device initiator bit as in section 2; a group frame has the multicast bit and mode 1 if the device is a member of the group, else 0.

Refusals (confirm with status):

| Condition | Status |
|---|---|
| not joined, or `user_state` not idle | `NWK_STATUS_INVALID_REQUEST` |
| destination is the own address | `NWK_STATUS_INVALID_PARAMETER` |
| no route and none may be searched; ED without parent | `NWK_STATUS_ROUTE_ERROR` |
| route discovery ended without a route | `NWK_STATUS_ROUTE_DISCOVERY_FAILED` |
| no free broadcast record | `NWK_STATUS_BT_TABLE_FULL` |
| frame plus security overhead too long, or security failed | `NWK_STATUS_DECRYPT_ERROR` |
| device left the network before transmission | `MAC_STA_BAD_STATE` |

For a request with an internal handle the buffer is freed instead of a confirm.

### 4.2 Confirm

`nsduHandle` and `status`. The status is a `zb_nwk_status_t` or the MAC status of the transmission. For a unicast it reports the first hop only. For a broadcast it reports the first transmission, not the repeats. `txTime` is not filled [DEV]. Exactly one confirm per request.

### 4.3 Indication

| Field | Content |
|---|---|
| `nsdu`, `nsduLen` | payload inside the same buffer, without security trailer |
| `dstAddrMode` | `APS_SHORT_GROUPADDR_NOEP` for a multicast frame, else `APS_SHORT_DSTADDR_WITHEP` |
| `dstAddr`, `srcAddr` | from the NWK header |
| `srcMacAddr` | MAC sender |
| `lqi` | of this frame |
| `securityUse` | NWK security was applied |
| `rxTime` | MAC timestamp if `timeStamp` in the NIB is set, else 0 |

### 4.4 Inter-PAN

- Request from APS: the same `nlde_data_req_t`, plus the information that the frame is inter-PAN, because `addrMode` alone cannot tell. `addrMode` is then the MAC destination mode: `ZB_ADDR_64BIT_DEV` uses `ieeAddr`, otherwise the frame is broadcast.
- Transmit: a 2-octet header (type 3, version 2) precedes the payload. The MAC source is the extended address. With an extended destination the frame is acknowledged; otherwise it goes to 0xFFFF. The destination PAN is 0xFFFF, or the peer's PAN during touchlink.
- Allowed while not joined. Never secured by NWK.
- Receive: the MAC indication is passed to APS unparsed, also when not joined.

## 5. Transmission

### 5.1 MAC request

- Short source and destination addresses; destination PAN from the PIB.
- Options: acknowledgement unless the MAC destination is 0xFFFF; indirect only when the next hop is an own child, authenticated or not, whose `rxOnWhileIdle` is 0 [PORT]. The unsecured frame that carries the first network key follows this rule too.
- While not joined only a rejoin request, a leave command and inter-PAN frames may be sent. Data requests are refused as in 4.1.
- Security needs 14 octets before and 4 octets after the payload. A security failure ends the request as in 4.1, or drops an NWK command, and increases the failure counter.
- A frame with radius 0 is never transmitted.
- Radius is decremented on receipt, not on transmission. A relayed frame keeps its source address, sequence number and control bits, except end device initiator, which the parent clears; it is secured anew.

### 5.2 End device

- Every unicast goes to the parent. A NWK broadcast also goes to the parent as MAC unicast (3.6.5). It goes to MAC 0xFFFF after `tl_edBrcDataSkipParentSet(TRUE)`, or for the leave announcement of a device that is no longer joined.
- Automatic polling: when `AUTO_QUICK_DATA_POLL_ENABLE` is TRUE and the receiver is off when idle, each data request restarts a series of polls. The first poll comes after macResponseWaitTime (`respWaitTime` × 15.36 ms, 491.52 ms by default), the others follow at `AUTO_QUICK_DATA_POLL_INTERVAL`, `AUTO_QUICK_DATA_POLL_TIMES` polls in total.

### 5.3 MCPS-DATA.confirm

Data frames with an APS handle: confirm to APS, unless the frame is a broadcast repeat or a relay, whose buffer is freed. Commands: buffer freed or used by their procedure.

| Handle | Follow-up |
|---|---|
| rejoin request | `nwk-join.md` 3 |
| rejoin response | `nwk-join.md` 4 |
| leave, direct or indirect | `nwk-join.md` 8 |
| end device timeout request | `nwk-join.md` 9 |
| network update | `nwk-join.md` 11 |
| route and status commands, link status | none beyond link bookkeeping |

ED role additionally: `MAC_STA_FRAME_PENDING` on a sleepy device triggers a data poll and counts as success. `MAC_STA_NO_ACK` from the parent on a receiver-on device gives a parent link failure indication.

Router role link bookkeeping for unicast:
- Success or frame pending: `transFailure` of the neighbour and the failure count of the route become 0, neighbour `age` becomes 0.
- `MAC_STA_NO_ACK`: both counts grow. When a count was already `NWKC_TRANSFAILURE_CNT_THRESHOLD` (the third failure in a row by default), a non-ED neighbour gets `outgoingCost` 0, and the route is treated as failed (`nwk-routing.md` 6). The counts restart.
- An indirect frame that expires does not count against a link.

## 6. Reception

### 6.1 Acceptance, in order of precedence

| Condition | Action |
|---|---|
| MAC destination PAN 0xFFFF, protocol version 3 | router role: pass to GP, even while leaving |
| MAC destination PAN 0xFFFF, version 2, not inter-PAN; or other version | drop |
| `user_state` is leaving | drop |
| frame not longer than its header | drop |
| inter-PAN | pass to APS |
| neither joined nor joining | drop |
| protocol version not 2, type 2, or radius 0 | drop, increase the validation drop counter |
| ED: MAC broadcast while the receiver is off when idle, or not from the parent | drop |
| NWK broadcast 0xFFFD on a receiver-off device; 0xFFFC on an end device; any other reserved broadcast | drop |
| own source address in a unicast | drop |
| ED: unicast for another address | drop |
| source routed, and neither is the device the destination, nor is the relay list empty, nor does the relay at the index equal the own address | drop |
| end device initiator set, ED role | drop |
| end device initiator set, router role, source not a known end-device neighbour, frame not a rejoin request | drop, and send the source a leave request with rejoin 1, remove children 0. [DEV] 3.6.2.2 names Mgmt_Leave_req here; the NWK leave request of 3.6.10.4.1 has the same effect and is used |

"Joining" means one of: a NWK rejoin is running (`state` is `NLME_STATE_REJOIN`) and its request has been sent, or `user_state` is `NLME_JOINING`. ZDO clears `joined` before a join or rejoin, so NWK must not rely on `joined` to receive the rejoin response or the first key. The candidate parent counts as the parent in this table.

A broadcast carrying the own source address is a duplicate of an own transmission if a record exists. Without a record see `nwk-join.md` 10.

### 6.2 Security

- Security bit set: unsecure before any use of the content. On failure the frame is gone.
- Security bit clear, device joined, security level not 0: data dropped; commands dropped except a rejoin request addressed to this device.
- Device joining and not yet authenticated: an unsecured rejoin response is accepted; unsecured data are passed to APS with `securityUse` FALSE, and APS accepts only a transport key (3.6.2.2). All other unsecured frames are dropped.
- Parent side: unsecured data from an own unauthenticated child are dropped like any other (3.6.2.2). Only the way down is open: APS sends the first key to the child with `securityEnable` FALSE.
- When joined and authenticated, an unsecured rejoin response is dropped.

### 6.3 Side effects of an accepted frame

- Router role: LQI average of the MAC sender. ED role: LQI of the parent.
- ED role: the frame-pending flag in the buffer header (`hdr.pending`, set by MAC) triggers another data poll; NWK clears it.
- The source address pair is learned into the address map when the frame was secured, contains the source IEEE address, and `NWK_HEADER_SRC_IEEE_INCLUDE` is TRUE. Commands that define their own learning do so regardless.
- Destination equal to the own address with a destination IEEE address that is not the own one: local address conflict (3.6.1.9.2).
- Router role: a frame from an own end-device child whose MAC sender differs from its NWK source, and that is not a known broadcast, proves that the child has moved; the child entry is removed (3.6.2.3).

### 6.4 Dispatch

- Own address, or broadcast for this device type: data to APS, command to its procedure. A device never delivers its own broadcast or group frame to its own APS.
- Group frame: `nwk-routing.md` 7.
- Unicast for another device, router role: relay by `nwk-routing.md` 3, if the radius is still above 0. Route replies, rejoin commands, leave, link status and timeout commands are never relayed.

## 7. Queued frames

- A unicast without a usable route waits for route discovery when its discover route field allows it. The same holds for a network report.
- Waiting must not hold packet buffers for long: they are few and shared with reception. How frames are kept is free. There must be room for several frames to different destinations at once.
- No room: an own frame is confirmed with `NWK_STATUS_ROUTE_ERROR`, a relayed one is dropped. `NWK_STATUS_FRAME_NOT_BUFFERED` is not used.
- Route found: all frames for the destination are sent in order of arrival, unchanged except for security.
- Discovery failed: each own frame is confirmed with `NWK_STATUS_ROUTE_DISCOVERY_FAILED`; relayed and internal frames are dropped, and a relayed one is reported to its source with status 0x00.
- No frame waits longer than 60 s. After that it is treated as after a failed discovery. In normal operation the discovery time ends the wait much earlier.
- Each own frame gets exactly one confirm with its own handle, whatever ends the wait, including leave and reset.
