# APS: application support sub-layer

## 0. Sources

- SDK headers: `aps_api.h`, `aps_stackUse.h`, `nwk.h`, `zb_af.h`, `zb_common.h`, `drv_nv.h`, `ev_buffer.h`, `zb_buffer.h`.
- Open SDK sources: group table, configuration variables, endpoint registry, power management, applications (as callers).
- Standard: Zigbee specification 05-3474-22 ("R22"), clauses 2.2, 4.4, Annex G. Section numbers below refer to it.
- Observed behaviour of existing stacks, stated as observations.
- Project decisions, stated as requirements.

Conventions: multi-byte on-air and NV fields are little-endian; bit 0 is the least significant. "Short broadcast" means an NWK address >= 0xFFF8. Roles: ED, R (router), C (coordinator). Unless stated otherwise a symbol exists in all three roles.

## 1. Symbols

| Symbol | Kind | Roles | Section |
|---|---|---|---|
| `aps_init`, `apsSetChnMsk` | function | ED R C | 3 |
| `aps_get_counter_value`, `aps_get_current_counter_value` | function | ED R C | 3.3 |
| `apsDataRequest`, `aps_data_request` | function | ED R C | 4 |
| `apsDataFragmentRequest` | function | ED R C | 8 |
| `apsTxDataPost`, `apsTxEventPost`, `aps_nwk_data_confirm_cb` | function | ED R C | 6 |
| `apsCleanToStopSecondClock` | function | ED R C | 6.6 |
| `aps_nwk_data_indication_cb`, `aps_duplicate_check`, `tl_apsDataIndRegister` | function | ED R C | 7 |
| `aps_interPanDataIndCb` | function | ED R C | 9 |
| `aps_me_bind_req`, `aps_me_unbind_req`, `aps_search_dst_from_bind_tbl`, `aps_bindingTblMatched`, `aps_bindingTblEntryGet`, `aps_bindingTblEntryNum`, `aps_bindingTblEntryDelByDstExtAddr`, `aps_bindingTab_clear`, `aps_userBindingTblRestore` | function | ED R C | 10 |

Signatures: `aps_stackUse.h` for `aps_nwk_data_confirm_cb`, `aps_nwk_data_indication_cb`, `aps_interPanDataIndCb`, `aps_bindingTblMatched`, `aps_data_request`, `apsTxDataPost` and `apsTxEventPost`; `aps_api.h` for all others.

`aps_ib` (`aps_api.h`, all roles) is defined by zbapi and by no other module. APS uses it and sets its initial values (section 3), but must not define it.

Declared in `aps_api.h` but provided by the open SDK source of the group table, so not to be defined in the library: `aps_groupTblNvInit`, `aps_groupTblReset`, `aps_me_group_add_req`, `aps_me_group_delete_req`, `aps_me_group_delete_all_req`, `aps_group_search`, `aps_group_search_by_addr`, `aps_group_ep_info_get`, `aps_group_list_get`, `aps_group_entry_num_get`, `aps_init_group_num_set`.

`aps_zdDataFilterNormal` and `aps_zdDataAllowInEphe` are declared in `aps_stackUse.h`, but they are neither exported by the library nor referenced by open sources. They stay undefined.

## 2. Configuration and the table sizing contract

The following variables and arrays are defined by the application build (open configuration source). The library reads them at run time and never writes the variables.

| Variable | Default | Unit / meaning |
|---|---|---|
| `APS_ACK_EXPIRY` | 2 | s, wait for an APS acknowledgement (apscAckWaitDuration, 2.2.7.1) |
| `APS_MAX_FRAME_RETRIES` | 3 | retransmissions after the first transmission (apscMaxFrameRetries) |
| `APS_INTERFRAME_DELAY` | 100 | ms between blocks of a window |
| `APS_MAX_WINDOW_SIZE` | 1 | blocks, 1..8 |
| `APS_FRAGMEMT_PAYLOAD_SIZE` | 64 | octets of ASDU per block |
| `APS_BINDING_TABLE_SIZE` | 8 | entries in `g_apsBindingTbl` |
| `APS_GROUP_TABLE_SIZE` | 4 | entries in `aps_group_tbl` |
| `APS_TX_CACHE_TABLE_SIZE` | 16 | entries in `aps_txCache_tbl` |
| `GROUP_MESSAGE_SEND_ADDRESS` | 0xFFFD | NWK broadcast address used for groupcast |

Sizing contract:

- `g_apsBindingTbl`, `aps_group_tbl` and `aps_txCache_tbl` are allocated in application-compiled code, and applications override the sizes. The library shall use only the `*_SIZE` variables. It shall never use `APS_BINDING_TABLE_NUM`, `APS_GROUP_TABLE_NUM` or `APS_TX_CACHE_TABLE_NUM`, because those have the values in force when the library was compiled.
- The `list` member of `bind_dst_list_tbl` is dimensioned with the library's compile-time number. Any instance used by the library must have room for `APS_BINDING_TABLE_SIZE` elements, whichever is in force at run time.
- Entry layouts of the three tables are those in `aps_api.h` and are part of the ABI.

## 3. State: AIB, initialisation, counters

### 3.1 `aps_ib` (2.2.7.2, Table 2-24)

Defined, zero-initialised, by zbapi.

| Field | Value after `aps_init` | Written later by |
|---|---|---|
| `aps_channel_mask` | all supported 2.4 GHz channels (11..26) | `apsSetChnMsk`, BDB, ZDO, application |
| `aps_use_ext_panid` | zero | BDB, API |
| `aps_designated_coordinator` | FALSE | ZDO |
| `aps_parent_announce_timer` | not touched here | ZDO: `APS_PARENT_ANNOUNCE_BASE_TIMER` + random 0..`APS_PARENT_ANNOUNCE_JITTER_MAX` s |
| `aps_nonmember_radius` | 2 | application |
| `aps_interframe_delay` | `APS_INTERFRAME_DELAY` | application |
| `aps_max_window_size` | `APS_MAX_WINDOW_SIZE`, 0 is taken as 1 | application |
| `aps_fragment_payload_size` | `APS_FRAGMEMT_PAYLOAD_SIZE` | application |
| `aps_use_insecure_join` | TRUE | BDB |
| `aps_authenticated` | FALSE | security service, BDB, touchlink |
| `aps_updateDevice_holdApsSecurity` | not touched | application, via `ZB_SET_UPDATE_DEVICE_APS_SEC_HOLD` |
| `aps_zdo_restricted_mode` | FALSE | application (WWAH) |

`aps_ib` is not written to NV by this module. `aps_use_insecure_join` defaults to TRUE as the SDK header states; Table 2-24 says FALSE. Choice: header.

A window size above 8 is treated as 8, since the acknowledgement bitfield has 8 bits.

### 3.2 `aps_init`

No parameters or return value. Called once before any other APS use, and again on a stack reset. Effects:

- the APS counter starts at a random value and the request handle allocator at 0;
- the transmission cache, fragmentation state and pending queues are empty;
- the group table is first reset with `aps_groupTblReset`, then loaded with `aps_groupTblNvInit`, and its count set from the entries in use. The open functions are used unmodified. The reset comes first because a shorter stored table leaves the remaining entries untouched; if loading fails, the table is reset again;
- the binding table is loaded from NV (section 10.2), with migration of the legacy format if only that exists; otherwise it is empty;
- the AIB receives the values above.

The callback registered with `tl_apsDataIndRegister` is not altered.

`apsSetChnMsk(mask)`: a mask with any bit outside the supported channels returns `APS_STATUS_INVALID_PARAMETER` and changes nothing. Otherwise it sets `aps_channel_mask` and returns `APS_STATUS_SUCCESS`.

### 3.3 APS counter

`aps_get_counter_value` returns the value for a new frame and advances the counter modulo 256. `aps_get_current_counter_value` returns the value most recently handed out and changes nothing. Every new APS data or command frame takes a new value; retransmissions and all blocks of a fragmented ASDU keep theirs.

### 3.4 Request handles

| Range | Use |
|---|---|
| 0x00..0x3F | application and ZDO data requests; allocated cyclically, skipping values still held in the transmission cache |
| 0x40..0x4B | stack-internal, `aps_handle_e` |

A ZDO Device_annce (profile 0x0000, Device_annce cluster) uses `APS_CMD_HANDLE_DEVICE_ANNOUNCE` instead of an allocated value. Handles >= 0x40 are never confirmed to AF.

## 4. APSDE-DATA.request (2.2.4.1.1)

### 4.1 `apsDataRequest(dataReq, asdu, length)`

Copies the request and ASDU into a new `zb_buf_t`, allocates the handle and writes it to `dataReq->handle`, and queues the request for processing in stack task context. The caller keeps ownership of its memory, which may be reused on return. `dataReq->apsCnt` is supplied by the caller.

| Return | Meaning |
|---|---|
| 0 | accepted; the outcome arrives as a confirm (section 5) |
| 0x06 | the ASDU does not fit in a stack buffer with header headroom |
| 0x39 | no buffer available |

No confirm follows a non-zero return.

### 4.2 `aps_data_request(p)`

`p` is a `zb_buf_t` starting with an `aps_data_req_t` whose `asdu` points into the same buffer, with enough free space in front of it for APS, security, NWK and MAC headers. The function takes ownership of the buffer in every case. A null buffer or null `asdu` is ignored without a confirm.

### 4.3 Addressing modes

| `dst_addr_mode` | Destination |
|---|---|
| 0x01 `APS_SHORT_GROUPADDR_NOEP` | group address |
| 0x02 `APS_SHORT_DSTADDR_WITHEP` | short address (unicast or broadcast) and endpoint |
| 0x03 `APS_LONG_DSTADDR_WITHEP` | IEEE address and endpoint |
| 0x00 and any other value | binding table, by source endpoint and cluster |

**Binding** (2.2.8.2.2, 2.2.8.4.1). The destinations are those stored for (cluster, source endpoint).

- No destination: confirm `APS_STATUS_NO_BOUND_DEVICE`. No memory for the list: confirm `APS_STATUS_INTERNAL_BUF_FULL`.
- One frame is sent per destination: the first without noticeable delay, the others 100 ms apart. Lack of a buffer delays the next one by a further 100 ms and loses none.
- The first frame uses the request's APS counter and handle. Each later one uses a new counter and an unused handle. Each destination is confirmed separately.
- A destination equal to the device's own IEEE address produces no frame. The ASDU is delivered locally as an indication, with the source set to the own short address (or the alias if used) and status 0; it is not confirmed.
- Fragmentation fields together with binding are a caller error, raised as `SYS_EXCEPTTION_ZB_APS_PARAM`.

**Group** (2.2.8.3). Never acknowledged and never APS-secured; those options are ignored.

- NIB multicast disabled: APS delivery mode "group", NWK destination `GROUP_MESSAGE_SEND_ADDRESS`, group address in the APS header.
- NIB multicast enabled: NWK multicast to the group address, APS delivery mode "broadcast", destination endpoint 0xFF, non-member radius from the AIB.
- APS does not deliver the frame to the sender's own member endpoints. Observation: local delivery depends only on what NWK loops back.

**Short broadcast.** Delivery mode "broadcast"; acknowledgement and APS security options are ignored.

**IEEE address.** Resolved through the stack address map. If it is unknown, or resolves to a broadcast address, the frame is held and a ZDP NWK_addr_req (2.4.3.1.1, single-device response, start index 0) is broadcast to 0xFFFC.

- The response whose ZDP sequence number matches the request updates the address map and releases the frame.
- A response with an error status is ignored; the timeout decides.
- Timeout: (`APS_ACK_EXPIRY` + 1) x `APS_MAX_FRAME_RETRIES` s, 9 s by default. Then confirm `APS_STATUS_NO_SHORT_ADDRESS`.
- While one request for an address is outstanding, a further data request to the same address is confirmed with `APS_STATUS_SHORT_ADDR_REQUESTING`.

### 4.4 Transmission options

`aps_tx_options`; names without the prefix `APS_TX_OPT_`.

| Bit | Name | Effect |
|---|---|---|
| 0x01 | `SECURITY_ENABLED` | APS encryption with the link key (see ss.md) |
| 0x02 | `DISABLE_NWK_KEY` | the request carries `enableNWKsecurity` = FALSE; translated by AF |
| 0x04 | `ACK_TX` | APS acknowledgement requested; unicast only |
| 0x08 | `FRAG_PERMITTED` | on a block, the extended header is present |
| 0x10 | `INCLUDE_NONCE` | extended nonce in the APS auxiliary header |
| 0x20 | `UNICAST_SKIP_ROUTING` | passed to NWK: send directly to the destination |
| 0x80 | `INTRA_PAN` | observation: despite the name, selects the inter-PAN path (section 9) |

### 4.5 Information passed to NWK (`nlde_data_req_t`)

Destination and address mode; radius (0 = NWK default); route discovery as configured in the NWK context; NWK security flag; handle; alias source address and alias NWK sequence number when aliased; non-member radius; skip-routing flag; the NSDU. With an alias, only the NWK source and sequence number are aliased; the APS counter remains the request's.

### 4.6 Errors found before transmission

| Status | Cause |
|---|---|
| `APS_STATUS_SECURITY_FAIL` | APS security processing failed. An NWK status indication with a security failure and the destination short address is also given to ZDO |
| `APS_STATUS_HANDLE_BACKING` | the handle is already in use in the cache |
| `APS_STATUS_INTERNAL_BUF_FULL` | no free cache entry, or no buffer to build the frame |
| `APS_STATUS_NO_BOUND_DEVICE`, `APS_STATUS_NO_SHORT_ADDRESS`, `APS_STATUS_SHORT_ADDR_REQUESTING` | see 4.3 |

## 5. APSDE-DATA.confirm (2.2.4.1.2)

Exactly one confirm follows each accepted request with a handle < 0x40, except for a binding destination that is the device itself. It is an `apsdeDataConf_t` in an event buffer, handed to `af_dataCnfHandler` through the task queue; AF frees it. All fields are filled except `tx_time`, which is not meaningful. If no event buffer is available the confirm is lost silently.

The destination is reported as requested (address and mode). For a binding transmission it is the individual destination.

`status` is an `aps_status_t`, an NWK status or a MAC status. Success is 0. A status returned by NLDE-DATA.confirm is passed on unchanged (2.2.4.1.1, 2.2.4.1.2): a missing MAC acknowledgement is `MAC_STA_NO_ACK`. `APS_STATUS_NO_ACK` means a missing APS acknowledgement. Observation: existing stacks may report `APS_STATUS_NO_ACK` for both. Choice: R22.

Confirms of internal handles have these effects instead:

- `APS_CMD_HANDLE_DEVICE_ANNOUNCE`, success: if the own IEEE address is mapped to a different short address, the map is corrected and the network information saved. On an ED the confirm, with any status, also starts the End Device Timeout Request, see below.
- `APS_CMD_HANDLE_SWITCH_KEY`, `APS_CMD_HANDLE_NWK_KEY`, `APS_CMD_HANDLE_TXKEYCMD_RELAY` (C): reported to the security service for the key update procedure (ss.md).

**End Device Timeout Request after a join or rejoin (ED).** APS is the initiator; neither ZDO nor NWK starts this one. Trigger: the confirm, whatever its status, of the Device_annce that ZDO sends once the device has joined or rejoined and is authenticated. Condition: own stack revision (node descriptor) above 20. 200 ms after the confirm APS calls `nwkEndDevTimeoutReqSend` with the NIB value `endDevTimeoutDefault` and configuration 0. A failed announcement does not suppress the request, since without it the device would send no keepalive. Repetitions as keepalive belong to NWK (nwk-join.md 9.2).

## 6. Transmission cache, acknowledgement, retry

### 6.1 `apsTxDataPost(ackNeed, addrReqNeed, interPAN, pdu, pCnf)`

Reserves an entry of `aps_txCache_tbl` for the APDU in buffer `pdu`. `pCnf` supplies destination address and mode, both endpoints, handle, APS counter and cluster. Returns the entry, or NULL with `pCnf->status` set to one of `APS_STATUS_HANDLE_BACKING`, `APS_STATUS_SHORT_ADDR_REQUESTING`, `APS_STATUS_INTERNAL_BUF_FULL`. On success the cache owns `pdu` until the final confirm. On failure the caller still owns it. Also used by the security service for frames relayed on behalf of others.

A new entry starts with `APS_MAX_FRAME_RETRIES` retries and an acknowledgement wait of `APS_ACK_EXPIRY` s.

### 6.2 `apsTxEventPost(txCache, evt, status)`

Reports an event on an entry; `status` is the result to confirm if the event ends the transmission. State machine (states carry the prefix `APX_TX_CACHE_STA_`, events `APS_TX_EVENT_`):

| State | Event | Result |
|---|---|---|
| `TODO` | `TX_TODO`, address unknown | issue address request, `ADDR_REQ` |
| `TODO` | `TX_TODO`, otherwise | send, `TXING` |
| `ADDR_REQ` | `TX_TODO` (address resolved) | send, `TXING` |
| `ADDR_REQ` | `DONE` (timeout) | confirm with status |
| `TXING`, `RETRY` | `WAITING_ACK` | `WAITING_ACK` |
| `TXING`, `WAITING_ACK`, `RETRY` | `RETRY`, acknowledgement requested and retries left | resend, reload the acknowledgement wait, `RETRY` |
| `TXING`, `WAITING_ACK`, `RETRY` | `RETRY`, otherwise | confirm with status |
| any active | `DONE` | confirm with status |

After the confirm the entry and its buffer are released. Total transmissions are at most 1 + `APS_MAX_FRAME_RETRIES`. A frame without acknowledgement request is never repeated by APS. If a buffer cannot be obtained for sending, the entry is confirmed with `APS_STATUS_INTERNAL_BUF_FULL`.

A relayed APDU need not be located at the normal payload position of its buffer; it must still be sent intact.

### 6.3 Retransmitted content

A retransmission keeps the APS counter, addressing and payload. NWK applies a new sequence number and frame counter each time. An APS-secured frame must be secured again with a higher APS frame counter (2.2.8.4.4), so the unsecured content has to remain available until the confirm. This is a requirement: each retransmission takes a fresh APS frame counter. Observation: existing stacks repeat the secured APDU unchanged; a receiver that checks counters for a unique key then drops every repetition of a frame it has already received (ss.md 6.4). A frame relayed for another device is repeated unchanged, since the relaying device cannot secure it.

### 6.4 `aps_nwk_data_confirm_cb(p)` (NLDE-DATA.confirm)

`p` is a `zb_buf_t` starting with an `nlde_data_cnf_t`; the function owns and frees it. The entry is found by handle among those in `TXING` or `RETRY`; an unknown handle is ignored.

| NWK/MAC status | Result |
|---|---|
| success, or frame pending | await the acknowledgement if requested, otherwise confirm success |
| `NWK_STATUS_ROUTE_DISCOVERY_FAILED`, `MAC_STA_TRANSACTION_EXPIRED` | confirm at once with that status |
| other, including `MAC_STA_NO_ACK` | retry if allowed; if this failure ends the transmission, confirm with this status unchanged |

### 6.5 Acknowledgement timing and matching

Waits are counted by a one-second clock, so an actual wait lies between `APS_ACK_EXPIRY` - 1 and `APS_ACK_EXPIRY` s. Expiry causes a retry with status `APS_STATUS_NO_ACK`.

An acknowledgement to data matches an entry only if APS counter, cluster, profile and both endpoints (swapped) agree (2.2.8.4.4), and the NWK source is the destination of the entry, when that is known. A command acknowledgement (format bit set) carries only the counter; it matches a command entry by counter and source. Observation: existing stacks compare only the counter. An acknowledgement that arrives before the NWK confirm of the frame it answers must also be accepted; observation: existing stacks ignore it and retransmit.

### 6.6 `apsCleanToStopSecondClock`

Called by power management before sleep. Stops the one-second clock if and only if no cache entry awaits an acknowledgement or an address and no duplicate record is still ageing. Otherwise it does nothing.

## 7. Reception

### 7.1 `aps_nwk_data_indication_cb(p)` (NLDE-DATA.indication)

`p` is a `zb_buf_t` starting with an `nlde_data_ind_t`; ownership passes to APS. Externally visible processing order:

1. Reject frames too short for the header that their frame control announces. This applies to all frame types.
2. Unicast and broadcast data whose profile and destination endpoint match nothing local are dropped without an acknowledgement. Matching rule: `af_profileMatchedLocal`.
3. Remove APS security (ss.md); a failure drops the frame.
4. Blocks of a fragmented ASDU go to section 8.
5. Send an acknowledgement if one is requested. If none can be produced, drop the frame so that the sender repeats it.
6. Reject duplicates. Duplicates have therefore been acknowledged again.
7. Notify the registered observer, then deliver.

Delivery: APS commands go to the security service, group data to section 7.5, other data to `af_aps_data_entry` through the task queue. Data is dropped if the device is not joined. An NWK multicast indication is treated as group-addressed to that address.

### 7.2 `aps_data_ind_t`

| Field | Content |
|---|---|
| `dst_addr_mode`, `dst_addr` | 0x01 and the group address, or 0x02 and the NWK destination |
| `src_addr_mode`, `src_short_addr` | 0x02 and the NWK source; inter-PAN: section 9 |
| `srcMacAddr` | MAC source of the last hop |
| `security_status` | `security_with_e` bits: APS and/or NWK security was applied. The header comment also lists other codes; they are not used |
| `rx_tick` | NWK reception time |
| `lqi`, `rssi` | of the last hop |
| `aps_counter`, `asdu`, `asduLength`, `profile_id`, `cluster_id`, endpoints | from the frame |
| `status` | 0 |

### 7.3 `tl_apsDataIndRegister(cb)`

Registers one observer; NULL disables it. It is called in stack task context with the `aps_data_ind_t` buffer for each accepted non-duplicate frame, commands included, before normal delivery. It must neither free nor keep the buffer.

### 7.4 `aps_duplicate_check(src_addr, aps_counter)`

Returns 1 if the pair was seen recently, otherwise 0. The most recent counter is remembered per source short address, and each call renews the record. Lifetime: `APS_ACK_EXPIRY` x `APS_MAX_FRAME_RETRIES` + 1 s, default 7. The record has room for 7 s only, so longer results saturate at 7. If a source cannot be recorded, the result is 0. Green Power uses this function with alias source and sequence number.

Observation: only one counter per source is remembered, so an interleaved older frame is not recognised as a duplicate.

### 7.5 Group delivery (2.2.8.3, 2.2.8.4.2)

A frame to a group that is in the group table is delivered once to each member endpoint, as a separate indication with `dst_ep` set to it. All member endpoints must receive it. A non-member frame is dropped. At least 3 group frames must be able to wait for delivery; the number is bounded, and further ones are dropped.

### 7.6 APS commands: acceptance by role

Commands whose NWK source is the device itself are dropped. Those accepted:

| Id | Command | C | R | ED |
|---|---|---|---|---|
| 0x05 | Transport-Key | - | yes | yes |
| 0x06 | Update-Device | yes | - | - |
| 0x07 | Remove-Device | - | yes, centralised only | - |
| 0x08 | Request-Key | yes | - | - |
| 0x09 | Switch-Key | - | yes | yes |
| 0x0E | Tunnel | - | yes | - |
| 0x0F | Verify-Key | yes | see ss.md 8.7 | see ss.md 8.7 |
| 0x10 | Confirm-Key | - | yes | yes |

Anything else is dropped silently.

## 8. Fragmentation (2.2.8.4.5)

### 8.1 Sender: `apsDataFragmentRequest(dataReq, asdu, length)`

The ASDU is copied; the caller keeps its memory. Exactly one outgoing fragmented transaction may exist at a time.

| Return | Meaning |
|---|---|
| 0 | accepted; one confirm follows for the whole transaction |
| 4 | another transaction is active |
| 10 | no memory |

- Block payload is `aps_fragment_payload_size`; the last block may be shorter. At most 255 blocks; a longer ASDU is refused with 10.
- All blocks share the APS counter. APS security is applied per block.
- Blocks of a window are sent `aps_interframe_delay` ms apart (0 is taken as 100). The same delay applies when no buffer was available.
- An acknowledgement is requested only on the last block of a window and on the last block of the ASDU.
- An acknowledgement matches as in 6.5, and its block number must be the first block of the current window (0 in the first window).
- Bitfield 0xFF moves the window forward. Otherwise the missing blocks are sent again, lowest first, requesting acknowledgement, with a fresh retry budget.
- Failure of any block ends the transaction with the status of that block (6.4) and frees everything held: `APS_STATUS_NO_ACK` when the acknowledgement wait expired, otherwise the NLDE-DATA.confirm status unchanged.
- The confirm carries the endpoints, destination, counter and handle of the request. Observation: some stacks return misplaced endpoint values here. Choice: header meaning.

### 8.2 Receiver

Exactly one reassembly may be active at a time, independently of the sender's transaction. Rejected silently, without acknowledgement: fragments of commands, group or broadcast frames, and frames to endpoint 0xFF; reserved fragmentation values; frames of another source or counter while a reassembly is active.

| Item | Value |
|---|---|
| Start | any block of the first window |
| Window | own `aps_max_window_size` |
| Limit | number of blocks x block size <= 504 octets, otherwise dropped |
| Timer | `APS_MAX_FRAME_RETRIES` x `APS_ACK_EXPIRY` s, about 6 s, started by the first block received and restarted when an acknowledgement is sent; expiry discards the reassembly silently. Shorter than the receiver timeout of 2.2.8.4.5 (about 8 s) |

The total number of blocks is known only from the first block, so buffering must cope with that block arriving late.

An acknowledgement is sent on the last block of the ASDU, on the last block of the window, and on any block of a window that has already been acknowledged once. Its block number is the lowest of the window. Bitfield: 1 for received blocks and for positions beyond the window or beyond the last block; 0 for missing ones.

A block from an already completed window is acknowledged again: block number the lowest of that window, bitfield 0xFF. 2.2.8.4.5 forbids this; the deviation is deliberate, because without it a lost acknowledgement stalls the sender. A block beyond the current window is dropped without acknowledgement.

A completed transaction is remembered until its timer ends, so that late repetitions are acknowledged and not delivered twice.

The result is delivered as one event buffer to `af_aps_data_fragment_entry` through the task queue. Layout: `aps_data_ind_t`, a 16-bit ASDU length, the ASDU; `asdu` and `asduLength` describe the whole ASDU.

## 9. Inter-PAN (Annex G)

**Transmission.** Selected by option 0x80. The compact APS header of section 11.4 is used, with neither APS nor NWK security and without acknowledgement or duplicate handling. The destination is a short address, group, or IEEE address, the last being passed in `ieeAddr` of the NWK request with extended address mode. The frame leaves by the inter-PAN path of NWK/MAC and is confirmed like other data.

**Reception: `aps_interPanDataIndCb(p)`.** `p` is a `zb_buf_t` with a MAC data indication (`zb_mscp_data_ind_t`), owned by APS. The payload is a 2-octet stub NWK header (G.3.2.1) followed by the inter-PAN APS header.

- The source PAN identifier is remembered so that a reply can be addressed to that PAN.
- The frame goes to the first registered endpoint whose simple descriptor lists the cluster as input or output. If there is none, or the frame is truncated, it is freed.
- `src_addr_mode` is 0x03 with the IEEE address, or 0x02 with the short address, as received.

## 10. Binding table (2.2.8.2)

### 10.1 Entry `aps_binding_entry_t`, packed, 14 octets

| Offset | Size | Field |
|---|---|---|
| 0 | 2 | cluster identifier |
| 2 | 1 | source endpoint |
| 3 | 1 | destination mode: 0x01 group, 0x03 IEEE address and endpoint |
| 4 | 9 | group address (2), or IEEE address (8) and endpoint (1); unused octets have no meaning |
| 13 | 1 | in use: 1, free: 0 |

Used entries are contiguous from index 0; a deletion closes the gap. Applications and ZDO read the table directly and rely on this.

### 10.2 Persistence

Module `NV_MODULE_APS`, item `NV_ITEM_APS_BINDING_TABLE_V2`, a single item holding the whole table: `APS_BINDING_TABLE_SIZE` x 14 octets. All of it is written, and all of it is read at initialisation. The NV driver accepts any stored item whose length is a multiple of the requested one. The table size must therefore be registered with `nv_itemLengthCheckAdd` before reading, or a larger stored table overruns the RAM table. With that, a stored multiple of the current size is cut to the current size; any other length leaves the table empty. Writing happens in a deferred task after each change.

### 10.3 Functions

| Function | Contract |
|---|---|
| `aps_me_bind_req` | `APS_STATUS_TABLE_FULL` if no entry is free (checked first, even for an existing binding); `APS_STATUS_INVALID_PARAMETER` for a destination mode other than 0x01 or 0x03, leaving the table unchanged; `APS_STATUS_SUCCESS` if added or already present (then no NV write) |
| `aps_me_unbind_req` | removes the exact match; `APS_STATUS_INVALID_BINDING` if absent |
| `aps_search_dst_from_bind_tbl(req, list)` | fills the destinations for the request's cluster and source endpoint, sets `totalCnt`, sets `txCnt` to 0; `APS_STATUS_NO_BOUND_DEVICE` if none. The caller provides room as in section 2 |
| `aps_bindingTblMatched(cluster, srcEp)` | TRUE if at least one binding exists |
| `aps_bindingTblEntryGet` | start of the table |
| `aps_bindingTblEntryNum` | number of used entries |
| `aps_bindingTblEntryDelByDstExtAddr(ext)` | removes every entry with that IEEE destination, adjacent ones included; saves if anything changed |
| `aps_bindingTab_clear` | empties the table and removes the NV item |

The source address of bind and unbind requests is not checked here; ZDO does that. ZDO maps `APS_STATUS_TABLE_FULL` to `ZDO_TABLE_FULL`, `APS_STATUS_INVALID_BINDING` to `ZDO_NO_ENTRY`, and other failures to not supported.

NWK needs to learn from APS whether an IEEE address is a binding destination, so that its address map entry is kept when the neighbour is removed.

### 10.4 Legacy table migration

Firmware before SDK 3.6.7.5 stored `aps_binding_table_t` under `NV_ITEM_APS_BINDING_TABLE`. With *n* the table dimension of that firmware:

| Part | Size | Content |
|---|---|---|
| header | 4 | source count, destination count, bound count, reserved |
| *n* x `aps_bind_tbl_t` | 20 each | one source and one destination element |
| *n* x *n* x `boundTblMapList_t` | 2 each | source index, destination index |

Total 4 + 2*n*(*n* + 10) octets. The IEEE addresses are not in it. They are in `NV_MODULE_ADDRESS_TABLE`, items `NV_ITEM_ADDRESS_FOR_BIND` (`zb_addrForBind_t`, 10 octets: a 16-bit mask of destination element indices and the IEEE address).

Conversion: each valid mapping yields one new entry. The destination mode of the old element is `APS_BIND_DST_ADDR_LONG` or `APS_BIND_DST_ADDR_GROUP`. Mappings with an index out of range, or whose address is not found, are skipped; the result is limited to the new table size. The new item is then written, and the old item and its address items are removed.

- At initialisation it runs automatically if the new item is absent and the old item's length corresponds to an *n* of 1..8.
- `aps_userBindingTblRestore(oldTbl, tblSize, eleNum)` does it for any *n* = `eleNum`. `oldTbl` is a work buffer owned by the caller. A null buffer, or a stored length other than `tblSize`, means nothing is done.

### 10.5 Group table record (open source, for reference)

`aps_group_tbl_ent_t`, packed, 28 octets: group address (2, 0xFFFF = free), 8 endpoints (0xFF = free), number of endpoints (1), name (16), reserved (1). Item `NV_ITEM_APS_GROUP_TABLE` holds the whole table. The open loader asks for the length of one entry; by the multiple rule of 10.2 it still loads up to the whole table, so a changed table size keeps the groups that fit.

## 11. Frame formats (2.2.5)

### 11.1 Frame control

| Bits | Field | Values |
|---|---|---|
| 0-1 | frame type | 0 data, 1 command, 2 acknowledgement, 3 inter-PAN |
| 2-3 | delivery mode | 0 unicast, 2 broadcast, 3 group; 1 reserved, dropped |
| 4 | acknowledgement format | 0 for data, 1 for a command acknowledgement |
| 5 | security | auxiliary header present |
| 6 | acknowledgement request | |
| 7 | extended header present | |

### 11.2 Data and command

| Frame | Fields in order (size) |
|---|---|
| data, unicast or broadcast | frame control (1), destination endpoint (1), cluster (2), profile (2), source endpoint (1), counter (1) |
| data, group | frame control (1), group (2), cluster (2), profile (2), source endpoint (1), counter (1) |
| command | frame control (1), counter (1), command identifier (1), command payload |

Then, if present: extended header, auxiliary security header, payload, MIC (4).

Extended header: extended frame control (1; bits 0-1: 0 none, 1 first block, 2 later block) and, if that is non-zero, block number (1). In the first block the block number is the total number of blocks; in later ones it is the index, starting at 1.

### 11.3 Acknowledgement

| Acknowledges | Frame |
|---|---|
| data | frame control (1), destination endpoint, cluster, profile, source endpoint, counter: 8 octets, endpoints swapped with respect to the data |
| data block | the same with the extended header bit, then extended frame control (1), block number (1), bitfield (1) |
| command | frame control 0x12, counter |

- Block acknowledgements are observed to carry extended frame control 2 even when the acknowledged block was the first; 2.2.5.2.3 asks for the same value. Accept both on reception; send 2.
- An acknowledgement to APS-secured data is APS-secured with the peer's link key, data key identifier, without extended nonce. If that is impossible because the peer's IEEE address is unknown, no acknowledgement is sent and the data is dropped.
- Command acknowledgements are never APS-secured.
- NWK security is used if and only if the acknowledged frame had it.
- Sent to the short source address with route discovery enabled and handle `APS_CMD_HANDLE_ACK`. Never repeated.

### 11.4 Inter-PAN

Frame control (1), group address (2, only with group delivery), cluster (2), profile (2), payload. G.3.3.

## 12. Exchanges with neighbours

| Peer | To APS | From APS |
|---|---|---|
| AF | data requests, whole or to be fragmented | data indications, reassembled indications, confirms |
| NWK | data indication and confirm; address map; own address; joined state | data requests; whether an address is a binding destination; duplicate ageing per address |
| MAC | inter-PAN indications | - |
| Security | result of securing and unsecuring; command frames to send, with address, handle, whether to acknowledge, APS and NWK security choice | received commands with source, destination, security applied; confirms of internal handles |
| ZDO | bind and unbind requests; NWK_addr_rsp | NWK_addr_req; security failure indication |
| Green Power | duplicate queries | - |

All callbacks run in stack task context.
