# NWK layer: overview, services, lifecycle

Sources
- SDK headers: `src/sdk/zigbee/nwk/includes` (`nwk.h`, `nwk_ctx.h`, `nwk_nib.h`, `nwk_neighbor.h`, `nwk_addr_map.h`), MAC, PHY, buffer, queue, NV, ZDO, APS and GP headers.
- Open SDK source: stack configuration defaults, BDB, touchlink, GP, OTA and sample applications (as callers).
- Standard: Zigbee specification 05-3474-22 (R22), chapter 3. Section numbers below refer to it.
- Observed behaviour: the Zephyr port, then the older library.

Companion files: `nwk-tables.md` (tables, NIB, NV), `nwk-frames.md` (formats, transmission, reception), `nwk-join.md` (discovery, joining, formation, leaving, timeouts, conflicts), `nwk-routing.md` (link status, routes, source routing, broadcast).

Marks used in all five files
- **[STD]** the standard was chosen over observed behaviour.
- **[PORT]** the Zephyr port corrects the older library; the corrected behaviour was chosen.
- **[DEV]** intended deviation from the standard; keep it.
- **[OBS]** observation about behaviour that a peer or application may rely on.

Further requirements are collected in section 9.

"Router role" means the router and the coordinator library unless one of them is named. "ED role" is the end-device library.

## 1. Execution model

- All NWK work runs in the stack task context: from the primitive queues, from posted tasks, or from `ev_timer` callbacks. Nothing here is interrupt-safe.
- A primitive is a `zb_buf_t` whose start holds the SDK structure for the primitive and whose `hdr.id` holds the primitive id.
- Upper layers send requests through `TL_Q_HIGH2NWK`; MAC sends confirms and indications through `TL_Q_MAC2NWK`; NWK sends MAC requests through `TL_Q_NWK2MAC`.
- Confirms and indications to APS and ZDO are posted as tasks, not called synchronously. The one exception is the callback of `tl_nwkDataIndRegister`.
- `ev_timer` callback return values: negative stops, 0 repeats with the same period, positive repeats with that period in ms.
- A 1 s periodic tick drives all ageing given in seconds.

### Buffer ownership

- Whoever receives a primitive owns its buffer and must free it, pass it on, or reuse it for the answer. Every path, including errors and malformed input, ends in exactly one of these.
- A confirm normally reuses the request buffer, or the buffer returned by the MAC confirm.
- After NWK posts a confirm or indication the receiver owns the buffer.
- A buffer of which NWK keeps a copy (queued or repeated frames) is released independently of that copy.

## 2. Entry points

| Function | Roles | Contract |
|---|---|---|
| `tl_zbNwkInit(coldReset)` | all | Initialise the layer, see 4. No return value |
| `tl_zbNwkTaskProc()` | all | Take at most one item from `TL_Q_HIGH2NWK`, then at most one from `TL_Q_MAC2NWK`, and dispatch each by `hdr.id`. An id the role does not implement (for example a poll confirm in the router role) is dropped and its buffer freed. [OBS] the older behaviour ignored such a buffer without freeing it |
| `is_device_factory_new()` | all | Returns `g_zbNwkCtx.is_factory_new` |
| `tl_nwkDataIndRegister(cb)` | all | Set or clear (NULL) one application hook. It is called synchronously for each data indication before the frame goes to APS, with the same buffer (`nlde_data_ind_t`). The hook must not free or keep the buffer |
| `tl_edBrcDataSkipParentSet(skip)` | all | Default FALSE. TRUE makes an end device transmit its own NWK broadcasts to MAC address 0xFFFF rather than to its parent. No effect in the router role |

### 2.1 Request handlers

Each takes one buffer holding the SDK request structure. All results are asynchronous. Details are in the companion files.

| Function | Id | Roles | Result |
|---|---|---|---|
| `tl_zbNwkNldeDataRequestHandler` | `NWK_NLDE_DATA_REQ` | all | data confirm to APS |
| `tl_zbNwkNlmeNwkDiscRequestHandler` | `NWK_NLME_NWK_DISCOVERY_REQ` | all | discovery confirm |
| `tl_zbNwkNlmeJoinRequestHandler` | `NWK_NLME_JOIN_REQ` | all | join confirm |
| `tl_zbNwkNlmeEDScanRequestHandler` | `NWK_NLME_ED_SCAN_REQ` | all | ED scan confirm |
| `tl_zbNwkNlmeLeaveRequestHandler` | `NWK_NLME_LEAVE_REQ` | all | leave confirm |
| `tl_zbNwkNlmeResetRequestHandler` | `NWK_NLME_RESET_REQ` | all | reset confirm |
| `tl_zbNwkNlmeSyncRequestHandler` | `NWK_NLME_SYNC_REQ` | ED | sync confirm |
| `tl_zbNwkNlmeNetworkFormationRequestHandler` | `NWK_NLME_NWK_FORMATION_REQ` | router, coordinator | formation confirm |
| `tl_zbNwkNlmePermitJoiningRequestHandler` | `NWK_NLME_PERMIT_JOINING_REQ` | router, coordinator | permit joining confirm |
| `tl_zbNwkNlmeStartRouterRequestHandler` | `NWK_NLME_START_ROUTER_REQ` | router, coordinator | start router confirm |
| `tl_zbNwkNlmeDirectJoinRequestHandler` | `NWK_NLME_DIRECT_JOIN_REQ` | router, coordinator | direct join confirm |
| `tl_zbNwkNlmeRouteDiscRequestHandler` | `NWK_NLME_ROUTE_DISCOVERY_REQ` | router, coordinator | route discovery confirm |

NLME-GET and NLME-SET have ids and structures in `nwk.h` but no handler. The NIB is read and written directly. [DEV] from 3.2.2.28 to 3.2.2.31.

### 2.2 MAC handlers

| Function | Id | Roles | Purpose |
|---|---|---|---|
| `tl_zbMacMcpsDataIndicationHandler` | `MAC_MCPS_DATA_IND` | all | received frame, `nwk-frames.md` 6 |
| `tl_zbMacMcpsDataConfirmHandler` | `MAC_MCPS_DATA_CNF` | all | end of a transmission, `nwk-frames.md` 5 |
| `tl_zbMacMlmeBeaconNotifyIndicationHandler` | `MAC_MLME_BEACON_NOTIFY_IND` | all | beacon, `nwk-join.md` 1 |
| `tl_zbMacMlmeScanConfirmHandler` | `MAC_MLME_SCAN_CNF` | all | scan finished; meaning depends on `g_zbNwkCtx.state`; in idle state the buffer is freed |
| `tl_zbMacMlmeAssociateConfirmHandler` | `MAC_MLME_ASSOCIATE_CNF` | all | child side of association |
| `tl_zbMacMlmeResetConfirmHandler` | `MAC_MLME_RESET_CNF` | all | completes a cold NLME-RESET |
| `tl_zbMacMlmeStartConfirmHandler` | `MAC_MLME_START_CNF` | all | completes formation, router start or PAN ID change; freed in any other state and in the ED role |
| `tl_zbMacMlmeOrphanIndicationHandler` | `MAC_MLME_ORPHAN_IND` | all | orphaned child; the ED role frees it |
| `tl_zbMacMlmeSyncLossIndicationHandler` | `MAC_MLME_SYNC_LOSS_IND` | all | not used in beaconless networks; buffer freed, nothing reported |
| `tl_zbMacMlmePollIndicationHandler` | `MAC_MLME_POLL_IND` | all | child keepalive or unknown child; the ED role frees it |
| `tl_zbMacMlmeAssociateIndicationHandler` | `MAC_MLME_ASSOCIATE_IND` | router, coordinator | parent side of association |
| `tl_zbMacMlmeCommStatusIndicationHandler` | `MAC_MLME_COMM_STATUS_IND` | router, coordinator | delivery result of an association or orphan response |
| `tl_zbMacMlmePollConfirmHandler` | `MAC_MLME_POLL_CNF` | ED | end of a data poll |

### 2.3 Other external functions

| Function | Roles | Described in |
|---|---|---|
| `nwkHdrParse`, `nwkHdrBuilder`, `getNwkHdrSize` | all | `nwk-frames.md` 1 |
| `tl_zbNwkNlmeNwkStatusInd` | all | 5 below |
| `tl_zbNwkStochasticAddrCal` | all | `nwk-join.md` 5 |
| `tl_zbNwkAddrMap*`, `tl_idxBy*`, `tl_zbExtAddr*`, `tl_zbShortAddrByExtAddr`, `tl_zbshortAddrByIdx`, `zb_address_ieee_by_short`, `tl_addrMappingForBind` | all | `nwk-tables.md` 3 |
| `tl_zbNeighbor*`, `tl_zbAdditionNeighbor*`, `nwk_neTblGetBy*`, `tl_nwkNeighborDeleteByAddrmapIdx`, `tl_neighborFrameCntReset`, `tl_allChildNodesRemove`, `tl_childNodesListGet` | all | `nwk-tables.md` 2 |
| `nwk_nodeAddrInfo*`, `nwk_parentNodeInfoStore`, `nwk_bindAddrInfo*` | all | `nwk-tables.md` 4 |
| `nwkEndDevTimeoutReqSend`, `keepaliveMsgSendStop` | ED | `nwk-join.md` 9 |
| `tl_zbNwkSendNwkStatusCmd` | router, coordinator | `nwk-frames.md` 3.3 |
| `tl_zbNwkLinkStatusStart`, `tl_zbNwkLinkStatusStop`, `tl_zbNwkSendLinkStatus` | router, coordinator | `nwk-routing.md` 1 |
| `tl_zbNwkAddrConflictDetect`, `tl_zbNwkAddrConflictStatusSend`, `tl_zbNwkStatusAddrConflictInd` | router, coordinator | `nwk-join.md` 10 |

## 3. Global data

### 3.1 `g_zbNwkCtx`

| Field | Meaning | Writers |
|---|---|---|
| `state` | operation in progress, `nlme_state_t`. Only one at a time; a request that needs the state while it is not idle is refused with `NWK_STATUS_INVALID_REQUEST` | NWK |
| `user_state` | `NLME_IDLE`, `NLME_JOINING` (address obtained, start-up not complete) or `NLME_LEAVING` | NWK sets joining when an association or rejoin succeeds, before the join confirm; ZDO sets leaving and returns to idle when start-up completes, fails or the leave ends |
| `is_factory_new` | no network data restored | NWK init; ZDO/BDB clears it after the first successful start |
| `joined` | device takes part in a network | ZDO on start-up result and leave; touchlink; BDB |
| `joined_pro` | a router-capable device joined a network of stack profile 1 and so works as an end device | NWK on join; ZDO clears it on failure |
| `is_tc` | device is the trust center | NWK init (warm coordinator), ZDO, security |
| `permit_join` | permit-joining window open | NWK |
| `joinAccept` | router role: the device may open the permit-joining window and create routes for new destinations | BDB sets it after commissioning; NWK clears it at a cold initialisation and sets it when a router or coordinator is initialised with a network restored from NV, so that the device works without BDB too |
| `discoverRoute` | default route discovery option for data requests; 1 after init | ZB API; read by APS |
| `parentIsChanged` | a rejoin ended at a different parent | NWK sets; BDB reads and clears |
| `panIdConflict`, `known_panids_cnt`, `known_panids`, `panidUpdateRecv`, `new_panid` | PAN ID conflict progress, `nwk-join.md` 11. The count field is 4 bits wide and the list holds `PANID_TABLE_SIZE` = 8 entries | NWK |
| `join` | discovery entry of the parent now being tried | NWK |
| `scanChannels`, `scanDuration` | parameters of the running formation | NWK |
| `formationInfo` | energy and PAN count per channel, index 0 is channel 11 | NWK |
| `manyToOneRepair`, `srcRouteRepair` | addresses of the frame whose failure is being reported | NWK |
| `router_started`, `curJoiningDevTimerEvt`, `leaveRejoin` | unused; leave zero | none |

### 3.2 Others

`g_zbInfo.nwkNib` (`g_zbNIB`) is described in `nwk-tables.md` 1. `g_zb_neighborTbl`, `g_nwkAddrMap`, `g_routingTab`, `g_brcTransTab` and, on the coordinator, `g_routeRecTab` have their storage in the open configuration source with sizes in companion variables; NWK must use those sizes, not the compile-time defaults. The routing and broadcast tables exist only in the router role, so an end device with its receiver on keeps its broadcast records (`nwk-routing.md` 7.1) in storage of this module. Applications and ZDO read them; only NWK writes, except `aps_dup_cnt` and `aps_dup_clock` in the address map, which belong to APS.

`g_zbNwkCtx` itself is defined by this module.

### 3.3 Tunables

Defined in the open configuration source, may be changed by the application, must be read at the time of use. That source defines the `NWKC_*`, `ROUTING_TABLE_SIZE` and `NWK_BRC_*` variables only for the router role, `NWK_ROUTE_RECORD_TABLE_SIZE` only for the coordinator and `AUTO_QUICK_*` only for the ED role. A library must not refer to a variable its role does not have, or the application will not link.

| Name | Default | Unit and meaning |
|---|---|---|
| `NWK_NEIGHBORTBL_ADD_LQITHRESHOLD` | 0x45 | lowest LQI for a new neighbour or a parent candidate |
| `NWK_UNAUTH_CHILD_TABLE_LIFE_TIME` | 5000 | ms, life of an unauthenticated child |
| `NWK_COST_THRESHOLD_ONEHOP` | 7 | largest link cost accepted in route discovery |
| `NWK_NEIGHBOR_SEND_OUTGOING_THRESHOLD` | 5 | link cost must be below this for direct neighbour delivery |
| `NWK_HEADER_SRC_IEEE_INCLUDE` | FALSE | add the source IEEE address to own data frames, and learn from it in received ones |
| `NWKC_TRANSFAILURE_CNT_THRESHOLD` | 2 | tolerated consecutive failures; the next one marks the link failed |
| `NWKC_INITIAL_RREQ_RETRIES` | 3 | repeats of an own route request |
| `NWKC_RREQ_RETRIES` | 2 | repeats of a relayed route request |
| `ROUTING_TABLE_SIZE` | 48 (24 on 826x) | entries |
| `NWK_ROUTE_RECORD_TABLE_SIZE` | 127 (64 on 826x) | entries, coordinator |
| `NWK_BRC_TRANSTBL_SIZE` | 12 | entries |
| `NWK_BRC_PASSIVE_ACK_ENABLE` | TRUE | passive acknowledgement |
| `NWK_BRC_JITTER` | 0x40 | ms, upper bound of the relay delay |
| `AUTO_QUICK_DATA_POLL_ENABLE` | TRUE | sleepy ED polls after sending data |
| `AUTO_QUICK_DATA_POLL_INTERVAL` | 250 | ms |
| `AUTO_QUICK_DATA_POLL_TIMES` | 3 | polls |
| `PRE_PARENT_FIRST_WHEN_REJOIN` | TRUE | try the previous parent first |
| `TL_ZB_ASSOCJOIN_PERMIT_PANID` | 0xFFFF | if not 0xFFFF, discovery keeps only this PAN ID |
| `TL_ZB_ASSOCJOIN_FILTER_PANID` | 0xFFFF | if not 0xFFFF, discovery ignores this PAN ID |
| `LONG_UPTIME_THRESHOLD` | 86400 | s, uptime from which the beacon flag `long_uptime` is set |

Used MAC PIB value `respWaitTime` has the unit 15.36 ms (960 symbols). Its default 32 gives 491.52 ms.

## 4. Initialisation

`tl_zbNwkInit(coldReset)`:
- Always: `g_zbNwkCtx` is zero except `discoverRoute` = 1; the address map, queued frames, broadcast records, routes, route discoveries and route records are empty; no NWK timer runs.
- Always: `seqNum` in the NIB becomes random (3.6.2.1).
- `coldReset` non-zero: the NIB takes its defaults with a zero extended PAN ID, and `is_factory_new` = 1.
- `coldReset` zero: the NIB restored from NV is kept, except that `stackProfile` always takes its default; `is_factory_new` = 0; a coordinator sets `is_tc`; the router role sets `joinAccept`.
- The neighbour table is rebuilt from NV when records exist (`nwk-tables.md` 4).
- `passiveAckTimeout` is not changed here: the value in force is the one in the NIB, 500 ms by default (`NWK_PASSIVE_ACK_TIMEOUT`).

The NIB must have been loaded from NV by the common module before this call. `joined` is not set here; ZDO sets it when start-up completes.

### NLME-RESET

- Refused while a NWK operation is running or the device is joined: nothing is reset and the confirm carries `NWK_STATUS_INVALID_REQUEST`. A refusal must never look like success. The upper layer leaves the network and clears `joined` first. [DEV] 3.2.2.21.3 defines no refusal.
- `warmStart` TRUE: the NIB, the address map and the neighbour entries stay [DEV]; discovery table, routes, route discoveries and route records are cleared; confirm success.
- `warmStart` FALSE: MLME-RESET is requested with default PIB. On its confirm the NIB defaults are loaded and `g_zbNwkCtx`, neighbour, discovery, address and routing tables are cleared (3.6.1.12) [STD]. The confirm carries success, or `MAC_STA_DISABLE_TRX_FAILURE` when the MAC reset failed.

## 5. Information exchanged with other layers

### APS
- Down: `nlde_data_req_t`, see `nwk-frames.md` 4.
- Up: `nlde_data_cnf_t` posted to `aps_nwk_data_confirm_cb`, `nlde_data_ind_t` posted to `aps_nwk_data_indication_cb`, inter-PAN frames posted to `aps_interPanDataIndCb` with the MAC indication in the buffer.
- NWK needs from APS: whether the device belongs to a 16-bit group; whether an extended address is used by a binding (such an address map entry must survive neighbour removal).

### End device timeout
An end device must ask its parent for a timeout after every join and rejoin (3.6.10.2). APS starts this: after the own device announcement has been sent it calls `nwkEndDevTimeoutReqSend` (`aps.md` 5). NWK repeats the request by itself only as a keepalive. ZDO does not send it.

### MAC
- MCPS-DATA, MLME-ASSOCIATE, SCAN, START, RESET, POLL, ORPHAN response; PIB fields read and written directly (short address, PAN ID, coordinator addresses, `associationPermit`, `rxOnWhenIdle`, channel, beacon payload and its length).
- The short address and PAN ID in the PIB and in the NIB must change together.
- `macPANId` must hold the PAN of the chosen parent before an association or rejoin request is handed to the MAC: the receive filter and the poll for the answer depend on it.
- MAC reports every association request, whatever `associationPermit` says. NWK checks the permit itself (`nwk-join.md` 4.1).
- Router role: before the MAC builds a beacon it calls NWK to bring the beacon payload and its length in the PIB up to date (`nwk-join.md` 1.1). The call is synchronous, takes no buffer and sends nothing. Its name is free and is agreed between the two modules.
- NWK uses the MAC service that sends one beacon request outside a scan (`nwk-join.md` 11).

### Security
- NWK needs: secure or unsecure a complete frame; whether security level is non-zero; whether frames must be secured (`secAllFrames`); whether a network key exists; whether an unsecured rejoin was requested (`aps_use_insecure_join`); the trust center address (all 0xFF means a distributed network).
- On receipt, successful unsecuring removes the auxiliary header from the parsed view and the 4-octet MIC from the length. On failure the security layer has already consumed the buffer.
- Security reports to NWK: a frame from a known neighbour (found by the source address of the auxiliary header) was authenticated. NWK then resets that neighbour's `age`; an unauthenticated child becomes a child (end device, stored in NV) or a sibling (router). `incomingFrameCnt` is updated by security to the received counter plus 1.
- Bad frame counter and bad key sequence number are reported to ZDO as NLME-NWK-STATUS.indication 0x11 and 0x12 with the MAC sender's address.
- When security ends the admission of a child (refused or timed out) the neighbour, address map and routing entries of that child are removed.
- Until a joining device has its network key, only the frame that brings the key travels unsecured, from the parent to the device (`nwk-join.md` 12.2). The parent, being authenticated, drops unsecured data from it (3.6.2.2).

### ZDO
Posted to ZDO, each with its SDK structure at the start of the buffer:

| Primitive | Structure | Notes |
|---|---|---|
| discovery confirm | `nlme_nwkDisc_cnf_t` | only `status` is meaningful; results are read from the discovery table |
| join confirm, join indication | `nlme_join_cnf_t`, `nlme_join_ind_t` | |
| formation, start router, permit joining confirm | one status octet | |
| direct join confirm | `nlme_directJoin_cnf_t` | |
| ED scan confirm | `nlme_edScan_cnf_t` | |
| leave confirm, indication | `nlme_leave_cnf_t`, `nlme_leave_ind_t` | confirm: `hdr.leaveRejoin` carries the rejoin flag of the request |
| reset, sync confirm | one status octet | sync in the ED role only |
| route discovery confirm | `nlme_routeDisc_cnf_t` | router role |
| NWK status indication | `nlme_nwkStatus_ind_t` | below |

`tl_zbNwkNlmeNwkStatusInd(arg, nwkAddr, status)` (all roles) writes `nlme_nwkStatus_ind_t` into the buffer `arg` and posts it to ZDO, which then owns it. For an address conflict ZDO hands the buffer back through `tl_zbNwkStatusAddrConflictInd`; for source route and many-to-one failures a concentrator starts a new many-to-one discovery; for a PAN ID update ZDO saves the network data; for parent link failure an end device counts failures and may rejoin.

ZDO also asks NWK to forget a device: its routes, route record, neighbour entry, NV records and address map entry.

`keepaliveRcvd` in the neighbour entry tells ZDO whether a child has sent a keepalive since this device started; ZDO needs it for the parent announcement (2.4.3.1.12). NWK clears it at start and for a new child, and sets it as described in `nwk-join.md` 9.1.

The energy scan confirm is laid out as `zdo.md` 6.16 requires: status, then one octet per requested channel of 11..26 in ascending order, without gaps and without a count. NWK converts the MAC result.

### GP
MAC frames whose NWK protocol version is 3 go unparsed to `cGp_mcpsDataInd` (router role).

## 6. One-second tick

Router role: route discovery expiry, routing and route record ageing, broadcast record expiry, unauthenticated child and end-device timeouts.
ED role: expiry of broadcast records. The end device does not count down its own timeout; it learns of a lost parent only from failed keepalives, polls and transmissions (`nwk-join.md` 9.2).
Neighbour ageing by link status runs from the link status period, not from this tick.

## 7. Role differences

| Subject | ED | Router | Coordinator |
|---|---|---|---|
| Next hop | always the parent | tables | tables plus route records |
| Address | assigned or random | assigned or random | 0x0000 |
| Children, permit joining, link status, routes | no | yes | yes |
| Concentrator | no | on request | by default |
| Acts on a leave request | from the parent only | if `leaveReqAllowed` | never |
| Keepalive | sends | receives | receives |
| Broadcast relay | no | yes | yes |

## 8. Exported symbols owned by this module

Signatures: `nwk.h`, `nwk_neighbor.h` and `nwk_addr_map.h`; `g_zbNwkCtx` in `nwk_ctx.h`. The headers win over any form shown here.

Data: `g_zbNwkCtx` (all roles).

All roles:
`getNwkHdrSize`, `nwkHdrParse`, `nwkHdrBuilder`, `is_device_factory_new`, `nwk_bindAddrInfoDelete`, `nwk_bindAddrInfoUpdate`, `nwk_neTblGetByExtAddr`, `nwk_neTblGetByShortAddr`, `nwk_nodeAddrInfoDelete`, `nwk_nodeAddrInfoStore`, `nwk_parentNodeInfoStore`, `tl_addrMappingForBind`, `tl_allChildNodesRemove`, `tl_childNodesListGet`, `tl_edBrcDataSkipParentSet`, `tl_idxByExtAddr`, `tl_idxByShortAddr`, `tl_neighborFrameCntReset`, `tl_nwkDataIndRegister`, `tl_nwkNeighborDeleteByAddrmapIdx`, `tl_zbAdditionNeighborEntryGetFromIdx`, `tl_zbAdditionNeighborReset`, `tl_zbAdditionNeighborTableNumGet`, `tl_zbAdditionNeighborTableUpdate`, `tl_zbExtAddrByIdx`, `tl_zbExtAddrByShortAddr`, `tl_zbExtAddrPtrByShortAddr`, `tl_zbShortAddrByExtAddr`, `tl_zbshortAddrByIdx`, `zb_address_ieee_by_short`, `tl_zbNeighborEntryGetFromIdx`, `tl_zbNeighborParentShortAddrGet`, `tl_zbNeighborTableChildEDNumGet`, `tl_zbNeighborTableDelete`, `tl_zbNeighborTableInit`, `tl_zbNeighborTableNumGet`, `tl_zbNeighborTableRouterValidNumGet`, `tl_zbNeighborTableSearchForParent`, `tl_zbNeighborTableSearchFromExtAddr`, `tl_zbNeighborTableSearchFromShortAddr`, `tl_zbNeighborTableUpdate`, `tl_zbNwkAddrMapAdd`, `tl_zbNwkAddrMapDelete`, `tl_zbNwkAddrMapEntryGet`, `tl_zbNwkAddrMapInit`, `tl_zbNwkInit`, `tl_zbNwkTaskProc`, `tl_zbNwkStochasticAddrCal`, `tl_zbNwkNlmeNwkStatusInd`, and the "all" rows of 2.1 and 2.2.

ED only: `keepaliveMsgSendStop`, `nwkEndDevTimeoutReqSend`, `tl_zbMacMlmePollConfirmHandler`, `tl_zbNwkNlmeSyncRequestHandler`.

Router and coordinator only: `tl_zbNwkAddrConflictDetect`, `tl_zbNwkAddrConflictStatusSend`, `tl_zbNwkStatusAddrConflictInd`, `tl_zbNwkLinkStatusStart`, `tl_zbNwkLinkStatusStop`, `tl_zbNwkSendLinkStatus`, `tl_zbNwkSendNwkStatusCmd`, and the "router, coordinator" rows of 2.1 and 2.2.

## 9. Further requirements

| No. | Requirement | Where |
|---|---|---|
| 1 | An end device keeps no timeout countdown of its own (optional in 3.6.10.6). Link and keepalive failure are the only triggers | `nwk-join.md` 9.2 |
| 2 | Rejoin response: indirect to a device whose receiver is off when idle, direct otherwise (3.4.7.1) | `nwk-join.md` 4.2 |
| 3 | An end device follows a PAN ID update and does not rejoin because of it | `nwk-join.md` 11 |
| 4 | The multicast option in route requests and replies is set only for a group (3.4.1.3.1, 3.4.2.3.1) | `nwk-routing.md` 4.3 |
| 5 | "No parent" is short address 0xFFFF everywhere, equal to the default `coordShortAddress` in the PIB. No open SDK source calls the function; library callers compare with 0xFFFF only | `nwk-tables.md` 2.3 |
| 6 | A refused NLME-RESET reports `NWK_STATUS_INVALID_REQUEST`; a failed MAC reset reports its own status. The route discovery confirm is given at the start of the discovery [DEV] | 4 above, `nwk-routing.md` 4.2 |
| 7 | A frame waits at most 60 s for a route | `nwk-frames.md` 7 |
| 8 | Join method 3 is not supported: `NWK_STATUS_UNSUPPORTED_ATTRIBUTE`, or `NWK_STATUS_INVALID_REQUEST` when the request names more than one channel (3.2.2.13.3) | `nwk-join.md` 3 |
| 9 | Formation excludes no channel by a fixed energy limit. The channel has the fewest networks and, among equals, the least energy (3.6.1.1) | `nwk-join.md` 6.1 |
| 10 | Beacon capacity follows from free table places. A new child starts with the LQI measured on its request | `nwk-join.md` 1.1, 4.1 |
| 11 | Parents with a link cost of at most 3 are preferred; others at or above the LQI threshold are used only when there is none [DEV] | `nwk-join.md` 2 |
| 12 | `leaveReqWithoutRejoinAllowed` filters leave requests whose rejoin bit is 0 (Table 3-58) | `nwk-join.md` 8.2 |
| 13 | `joinAccept` is set for a router restored from NV | 3.1 and 4 above |
