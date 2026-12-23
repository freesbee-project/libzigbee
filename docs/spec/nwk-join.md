# NWK discovery, joining, formation, leaving, timeouts, conflicts

Sources
- SDK headers: `nwk.h`, `nwk_ctx.h`, `nwk_neighbor.h`, `tl_zb_mac.h`, `tl_zb_mac_pib.h`, `zdo_api.h`.
- Open SDK source: BDB, touchlink and sample applications as callers; configuration defaults.
- Standard: R22 3.6.1, 3.6.7, 3.6.10.
- Observed behaviour: Zephyr port, older library.

Marks and terms: see `nwk.md`. "Idle" means `g_zbNwkCtx.state` is `NLME_STATE_IDLE`; every procedure returns to it before its confirm.

## 1. Beacons

### 1.1 Payload (`zb_mac_beacon_payload_t`, 15 octets, 3.6.7)

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | protocol id, 0 |
| 1 | 1 | bits 0-3 stack profile, bits 4-7 protocol version 2 |
| 2 | 1 | bit 0 long uptime, bit 1 trust center connectivity, bit 2 router capacity, bits 3-6 depth, bit 7 end device capacity |
| 3 | 8 | extended PAN ID |
| 11 | 3 | transmit offset, 0xFFFFFF |
| 14 | 1 | update id |

Bits 0 and 1 of octet 2 are reserved in R22 and used here as declared in the SDK header [DEV].

- End device capacity: 1 when an end-device child can be admitted, that is, fewer than `TL_ZB_CHILD_TABLE_SIZE` children, a place in the neighbour table (free or by eviction) and a free entry in the address map (`TL_ZB_NWK_ADDR_MAP_SIZE`).
- Router capacity: 1 when a place in the neighbour table and a free address map entry exist.
- Both are 0 when the own depth is at `maxDepth`. They do not depend on permit joining, because rejoining devices use them too.
- Long uptime: 1 when uptime exceeds `LONG_UPTIME_THRESHOLD`.
- Trust center connectivity: 1 on the coordinator, and when a usable route or valid neighbour link to `managerAddr` exists.
- NWK writes the payload and its length to the PIB when formation or router start succeeds; before that the length is 0 and the MAC sends no beacon. From then on the content must be current in every beacon: MAC asks NWK before each one (`nwk.md` 5), so changes of children, PAN ID, depth or update id need no other trigger.

### 1.2 Beacon indication

A beacon is valid when the payload has 15 octets, protocol id 0, version 2. Others are ignored. A transmit offset other than 0xFFFFFF marks a beaconed network and is ignored too.

| `state` | Stored in the discovery table |
|---|---|
| discovery | association permit set, and PAN ID allowed by `TL_ZB_ASSOCJOIN_PERMIT_PANID` and `TL_ZB_ASSOCJOIN_FILTER_PANID` |
| rejoin | extended PAN ID equals the one requested |
| formation | every beacon; PANs are counted per channel |
| other | not stored; a joined router uses it for section 11 and to refresh the depth of a known neighbour |

`potentialParent` is 1 when the stack profile equals the own one and the beacon offers capacity for the own device type. On rejoin the previous parent is accepted without end device capacity, because it may still count this device. `deviceType` is coordinator when the beacon's superframe specification has the PAN coordinator bit, else router.

## 2. Discovery and choice of parent

NLME-NETWORK-DISCOVERY.request (`nlme_nwkDisc_req_t`), all roles:

| Condition | Confirm status |
|---|---|
| not idle | `NWK_STATUS_INVALID_REQUEST` |
| no valid channel (11-26) in `scanChannels` | `NWK_STATUS_INVALID_PARAMETER` |
| active scan ended | status of the scan |

[DEV] the network descriptors in the confirm are not filled. ZDO and BDB read the discovery table. The table is not cleared at the start; ZDO resets it.

Parent candidates:
- `lqi` at least `NWK_NEIGHBORTBL_ADD_LQITHRESHOLD`, `potentialParent` 1, extended PAN ID equal to the requested one (zero matches any, association only).
- Association also needs the permit bit.
- Update id not older than others of the same network, compared with wrap-around (3.6.1.4.1) [STD]. On rejoin it must also not be older than the own `updateId`. On association the own value says nothing about the new network and is not compared.
- Order: on rejoin the previous parent first if `PRE_PARENT_FIRST_WHEN_REJOIN`; then candidates whose link cost (`nwk-routing.md` 1.1) is at most 3; the rest only when none of those is left [DEV]. The standard accepts only a cost of at most 3; the fallback lets a device at the edge join at all. Within a group the highest LQI wins. Depth is not considered (stack profile 2).
- A candidate that was tried loses `potentialParent`, so that the next attempt takes another one.

## 3. Joining, child side

NLME-JOIN.request (`nlme_join_req_t`), all roles. `rejoinNwk` selects the method. Not idle: `NWK_STATUS_INVALID_REQUEST`. Method 3 (change channel) is not supported: `NWK_STATUS_UNSUPPORTED_ATTRIBUTE`, or `NWK_STATUS_INVALID_REQUEST` if `scanChannels` names more than one channel (3.2.2.13.3) [STD]. Method 0 on a joined device: `NWK_STATUS_INVALID_REQUEST`; ZDO clears `joined` first.

Confirm `nlme_join_cnf_t`: status, and on success own address, channel, extended PAN ID.

On success of association and rejoin `user_state` becomes joining. It returns to idle when ZDO reports authentication or failure. `joined` is set by ZDO.

### 3.1 Association (method 0, 3.6.1.4.1)

- Uses the discovery table; no scan of its own. No candidate: `NWK_STATUS_NOT_PERMITTED`.
- Before MLME-ASSOCIATE.request is posted, `macPANId` is set to the candidate's PAN ID and `macRxOnWhenIdle` to the receiver-on bit of the capability. PAN ID, extended PAN ID and capability go to the NIB; `parentInfo` becomes 0. The request names the candidate's channel, PAN and address. This is repeated for each candidate, since their PAN IDs may differ.
- A router that finds a network of stack profile 1 joins as an end device (`joined_pro`, device type 0).
- MAC confirm not successful: next candidate. None left: the last MAC status is the join status.
- MAC success: address, update id, depth (parent + 1, at most `maxDepth`), and coordinator addresses are recorded. The parent enters address map and neighbour table (`nwk-tables.md` 2.2). If a table has no room: `NWK_STATUS_NEIGHBOR_TABLE_FULL`.

### 3.2 Orphan join (method 1, 3.6.1.4.3)

- Orphan scan on the requested channels. Failure: `NWK_STATUS_NO_NETWORKS` [STD]. [OBS] the MAC scan status was seen instead; callers only test for success.
- Success: the MAC has returned to the channel it was on before the scan. NWK takes the parent's channel from the confirm, which is the highest requested channel not contained in `unscannedChannels` (`mac.md` 10), and sets it before anything is sent and before the join confirm, which reports it.
- The parent is the device that answered, taken from the coordinator addresses in the PIB. It is stored as a router, or as coordinator if its address is 0x0000, with `lqi` 0 until its first frame. `parentIsChanged` is set if it is another parent than before.

### 3.3 NWK rejoin (method 2, 3.6.1.4.2)

- Active scan on the requested channels. Scan failure: the MAC status is the join status. No candidate: `NWK_STATUS_NOT_PERMITTED`.
- If the own address is 0x0000 or not a valid device address, a random one is chosen first.
- For each candidate the device first tunes to its channel and sets `macPANId` and the coordinator addresses in the PIB to it; `parentInfo` becomes 0. The rejoin request then goes to it; allocate-address in the capability is 0 (self-selected address).
- Not acknowledged: next candidate. Acknowledged: wait for the response.
- The wait lasts at least macResponseWaitTime (`respWaitTime` × 15.36 ms, 491.52 ms by default). It may be somewhat longer. A device with its receiver off must poll the candidate within the wait, more than once, so that a response queued late is still fetched (3.6.1.4.2). No response at the end: next candidate.
- The response must come from the candidate, be addressed to this device, and pass 6.2 of `nwk-frames.md`. Refusal status or address 0xFFFF: next candidate.
- Success: address and PAN ID in NIB and PIB, update id, depth, parent entry replaced, `parentIsChanged` = 1 if the parent is another one than before, `user_state` joining, confirm success.
- A response that arrives after the wait has ended is ignored.
- When all candidates have failed, channel, PAN ID, short address and extended PAN ID are again those of the network the device wants to rejoin, so that a later attempt or an orphan scan can work.

### 3.4 Unsolicited rejoin response

Accepted when joined, secured, from the parent, status 0, and addressed to the own IEEE address. The new address is adopted in NIB, PIB and address map, saved to NV, and announced through ZDO's device announcement. ZDO is told with status `NWK_COMMAND_STATUS_NETWORK_ADDRESS_UPDATE` [STD].

## 4. Joining, parent side (router role)

### 4.1 Association indication

| Condition | Response status, address |
|---|---|
| `associationPermit` is 0, or the device is not joined or not started as a router | no response, buffer freed (3.6.1.4.1) |
| own depth at or above `maxDepth` | `MAC_STA_PAN_AT_CAPACITY`, 0xFFFF |
| neighbour, child or address table full | `MAC_STA_PAN_AT_CAPACITY`, 0xFFFF |
| accepted | success, address |

- NWK checks the permit itself. MAC passes up every request.
- Known extended address with the same device type keeps its address. With another device type the old records are removed first.
- New device: random address if it asks for one, else 0xFFFF.
- New entry: unauthenticated child, `authTimeout` from `NWK_UNAUTH_CHILD_TABLE_LIFE_TIME`, `lqi` as measured on the request, `keepaliveRcvd` FALSE, depth own + 1. The LQI threshold does not refuse a child. With security level 0 it is a child at once.
- The result of the delivery arrives as communication status. Success or frame pending: NLME-JOIN.indication with `rejoinNwk` 0. Otherwise nothing is reported and the entry times out.

### 4.2 Rejoin request

- Independent of permit joining.
- Needs the source IEEE address; without it dropped.
- Secured: accepted, the device becomes child (end device, stored in NV) or sibling (router) at once.
- Unsecured: refused in a distributed network, and when the capability contradicts the entry known for the device; else accepted as unauthenticated child.
- Address: a device already known by its IEEE address with the same device type gets the address recorded for it. Otherwise the source address of the request is accepted, if it is a valid device address and does not conflict; else a new random address is given (3.6.1.4.2) [STD]. The response itself is addressed to the source address of the request.
- The entry takes the LQI of the request; `keepaliveRcvd` becomes FALSE.
- Refusal: status `MAC_STA_PAN_AT_CAPACITY` or `MAC_STA_PAN_ACCESS_DENIED`, address 0xFFFF.
- Response sent indirectly to a receiver-off device, directly otherwise (3.4.7.1) [STD].
- When the response was delivered: NLME-JOIN.indication with `rejoinNwk` 2 and `secureRejoin` as received. Not delivered: no indication; a new unauthenticated entry times out.

### 4.3 Orphan indication

Only for a device recorded as child: MLME-ORPHAN.response with its short address and `associated` TRUE. After delivery NLME-JOIN.indication with `rejoinNwk` 1 and `secureRejoin` TRUE. For others nothing is sent.

### 4.4 Direct join request (`nlme_directJoin_req_t`)

| Condition | Confirm status |
|---|---|
| own extended address | `NWK_STATUS_INVALID_PARAMETER` |
| already a neighbour | `NWK_STATUS_ALREADY_PRESENT` |
| no table space | `NWK_STATUS_NEIGHBOR_TABLE_FULL` |
| added | `NWK_STATUS_SUCCESS` |

An end device becomes a child, a router a sibling, with `lqi` 0. The short address is `nwkAddr` of the request [DEV]. Nothing is sent.

### 4.5 Join indication

`nlme_join_ind_t`: extended and short address, capability, method, secured flag. Security then authenticates the device; its result returns as described in `nwk.md` 5. The join counter of the diagnostics grows with each indication.

## 5. Address assignment

`tl_zbNwkStochasticAddrCal()` (all roles) returns a random address from 0x0001 to 0xFFF7 that is neither the own address nor in the address map (3.6.1.7). It reserves nothing. Tree addressing is not supported.

## 6. Formation and router start (router role)

### 6.1 NLME-NETWORK-FORMATION.request (`nlme_nwkFormation_req_t`)

- Not idle or joined: `NWK_STATUS_INVALID_REQUEST`.
- Own address: `distributedNwkAddr` for a distributed network, else 0x0000. An invalid distributed address: `NWK_STATUS_INVALID_REQUEST`.
- Energy scan of the channels, skipped when there is only one. No channel is excluded by its energy; 3.6.1.1 leaves the acceptable level to the implementation. No valid channel in the request: `NWK_STATUS_INVALID_PARAMETER`. A failed scan: its status (3.2.2.5.3) [STD].
- Active scan of these channels; `MAC_STA_NO_BEACON` is a good result.
- Channel: the one with the fewest PANs, and among equals the one with the least energy (3.6.1.1, 3.2.2.5.3 step 6 d).
- PAN ID: the NIB value if it is not 0xFFFF, else random and not 0xFFFF. If it is in use on the chosen channel, another free one is taken. None free: `NWK_STATUS_STARTUP_FAILURE`.
- MLME-START without beacons (beacon order 15), PAN coordinator set by the coordinator library.
- Success: PAN ID, address, receiver on; extended PAN ID becomes the own IEEE address if it was zero; own addresses enter the address map; beacon payload set. Confirm with the MAC status, or `NWK_STATUS_STARTUP_FAILURE`.

### 6.2 NLME-START-ROUTER.request

Not idle, or no valid own address: `NWK_STATUS_INVALID_REQUEST`. `joined` is not required, because ZDO sets it only when the start succeeds. Otherwise MLME-START on the current channel and PAN, not as PAN coordinator, then beacon payload set and confirm with the MAC status. Used after joining and after a restart from NV.

### 6.3 NLME-ED-SCAN.request (all roles)

Not idle: `NWK_STATUS_INVALID_REQUEST`. Otherwise an energy scan of the requested channels. The confirm is `nlme_edScan_cnf_t` at the start of the buffer (`zdo.md` 6.16): the scan status, then one energy octet per requested channel of 11..26 in ascending order, without gaps. It has no count; ZDO derives the number from the mask it asked for. The MAC confirm has another layout, so NWK converts it. With a status other than success no values follow.

## 7. Permit joining (router role)

NLME-PERMIT-JOINING.request:

| `permitDuration` | Effect |
|---|---|
| 0 | close |
| 1 to 0xFE | open for that many seconds; a new request restarts the time |
| 0xFF | open until closed |

- Requires router capability, `joined` and `joinAccept`; otherwise `NWK_STATUS_INVALID_REQUEST`.
- Opening and closing set `associationPermit` in the PIB, `permit_join`, and the beacon payload. Expiry closes without a message to ZDO.

## 8. Leaving (3.6.1.10)

### 8.1 NLME-LEAVE.request

| `deviceAddr` | Condition | Action |
|---|---|---|
| zero or own | any; [DEV] also when not joined, where 3.2.2.18.3 asks for `NWK_STATUS_INVALID_REQUEST` | announce and confirm, below |
| other | not joined | `NWK_STATUS_INVALID_REQUEST` |
| other | not in the neighbour table | `NWK_STATUS_UNKNOWN_DEVICE` |
| other | unauthenticated child | `NWK_STATUS_SUCCESS`, nothing sent; NWK removes the child's records (3.6.1.10.2) |
| other | in the neighbour table | leave command, request 1, `rejoin` and `removeChildren` from the request, destination IEEE present; indirect to a sleepy child |

- Own leave: leave command to 0xFFFD, request 0, remove children 0 [DEV], `rejoin` from the request. The confirm follows the transmission and has a zero `deviceAddr`; ZDO recognises the own leave by it [PORT]. `hdr.leaveRejoin` carries the rejoin flag.
- [DEV] The request can remove any neighbour, router or end device, and the application reaches this through `zb_nlmeLeaveReq`. 3.2.2.18.3 allows end devices only. Mgmt_Leave_req is narrower: ZDO passes on only a target that is an end-device neighbour (`zdo.md` 6.12).
- Remote: the confirm has the device address and the MAC status.
- ZDO then ends the membership: it stops link status or polling and keepalive, waits, and clears or keeps network data according to the rejoin flag. For a remote device ZDO asks NWK to forget it when the leave could not be delivered.

### 8.2 Receiving a leave command

Dropped when not joined or when the source address is unknown.

| Case | ED | Router | Coordinator |
|---|---|---|---|
| request 1, unicast to this device | leave if sent by the parent | leave if `leaveReqAllowed` | drop |
| request 1, broadcast | drop | drop | drop |
| request 0, from the parent, remove children 1 | leave | leave | not applicable |
| request 0, otherwise | indication | indication | indication |

- Filter: a NWK leave command with request 1 and rejoin 0 is dropped when `leaveReqWithoutRejoinAllowed` is 0 (Table 3-58) [STD]. The filter does not apply to Mgmt_Leave_req, to the local NLME-LEAVE.request or to commands with request 0.
- "Leave" is the own leave of 8.1 with the received rejoin flag.
- "Indication" is NLME-LEAVE.indication with the sender's IEEE address and rejoin flag. ZDO then removes the device.

### 8.3 Unknown device polling

A data poll from a device that is not a neighbour is answered with a leave command placed in the indirect queue: request 1, rejoin 1, no destination IEEE address (3.6.10.4). At most one such command is queued per address at any time. Only a poll with a short address is answered, and only by a joined device.

## 9. End device timeout and keepalive (3.6.10)

### 9.1 Parent

- Default timeout of a new or restored child without own value: `endDevTimeoutDefault`.
- Timeout request: value above 14 or configuration not 0 gives status incorrect value, nothing changed. Sender not an end-device neighbour: dropped. Else `devTimeout` and `timeoutCnt` take the value, `endDevCfg` is stored, `keepaliveRcvd` set, NV record written, status success.
- Parent information in the response: `parentInfo` of the NIB if it contains `END_DEV_TIMEOUT_REQ_KEEPALIVE_BIT`, else `MAC_DATA_POLL_KEEPALIVE_BIT`.
- Data poll of a known child: `timeoutCnt` restarts and `keepaliveRcvd` is set, unless the parent supports only the timeout request method.
- ZDO reads `keepaliveRcvd` of each end-device child for the parent announcement (`zdo.md` 6.14). It is FALSE after start-up and for a new child, and TRUE from the first keepalive of either kind.
- Response sent indirectly to a sleepy child.

### 9.2 End device

| Function (ED role) | Contract |
|---|---|
| `nwkEndDevTimeoutReqSend(reqTimeoutEnum, endDevCfg)` | Send the request to the parent. No effect without a parent or a free buffer. Called by APS after the own device announcement that follows each join and rejoin (`aps.md` 5), and by NWK for its keepalive; no confirm |
| `keepaliveMsgSendStop()` | Stop the keepalive timer. Safe when it is not running |

- Request sent: a sleepy device polls for the response after macResponseWaitTime (`respWaitTime` × 15.36 ms). Not acknowledged: NLME-NWK-STATUS.indication 0x09 with the parent's address.
- Response accepted only from the parent and with status success [PORT]: `parentInfo` is stored, and the keepalive starts with the timeout that was requested. Other status: the parent uses its default timeout; no keepalive.
- No response to the first request after a join: the parent is a legacy device (3.6.10.2). No keepalive, no failure report.
- Keepalive period: one third of the timeout, so that one lost keepalive does no harm (3.6.10.3). Method: data poll if bit 0 of `parentInfo` is set, else timeout request if bit 1 is set, else none. It ends when the device is no longer joined.
- A keepalive has failed when its transmission is not acknowledged, or when a timeout request sent as keepalive gets no response within macResponseWaitTime or one with another status than success (3.6.10.3) [STD]. Each failure gives NLME-NWK-STATUS.indication 0x09 with the parent's address. ZDO counts them and starts the search for a parent.
- The end device does not count down its timeout, and NWK never starts a rejoin by itself. `devTimeout` and `timeoutCnt` of the parent entry have no effect.

### 9.3 Sync (ED role)

- NLME-SYNC.request with `track` FALSE and a parent: MLME-POLL to the parent, and confirm with the MAC status. Otherwise confirm `NWK_STATUS_INVALID_PARAMETER`.
- Poll confirms that belong to a running rejoin or to internal polls give no sync confirm.
- `MAC_STA_NO_ACK` from the parent additionally gives NLME-NWK-STATUS.indication 0x09.

## 10. Address conflicts (3.6.1.9)

Only when `uniqueAddr` is FALSE.

Detection:
- `tl_zbNwkAddrConflictDetect(arg, nwkAddr, ieeeAddr)` (router role) compares an address pair learned from a frame or device announcement. A conflict exists when `nwkAddr` is the own address and `ieeeAddr` is not the own one, or when a neighbour with `nwkAddr` has another known IEEE address. Address 0x0000 is never treated as a conflict.
- TRUE: a conflict was found, handling has begun, and `arg` was taken over. FALSE: `arg` still belongs to the caller. The conflict counter grows.
- A broadcast with the own source address and no record is a local conflict, but not within the first `nwkBroadcastDeliveryTime` of operation [STD].

Handling:
- Report: network status 0x0D with the address, broadcast to 0xFFFD after a random delay of at most 64 ms (nwkcMaxBroadcastJitter). If the same report is received before, the own one is cancelled.
- Conflict with the own address, router: new random address, saved to NV, announced by a device announcement. The coordinator keeps 0x0000.
- Conflict with an end-device child: the parent chooses a new address and sends an unsolicited rejoin response with it, indirectly to a sleepy child. The old address stays usable for that frame; tables and NV take the new one.
- Conflict with any other device: routes and route records to the address are deleted.
- An end device does not detect; it changes its address through 3.4.

| Function (router role) | Contract |
|---|---|
| `tl_zbNwkStatusAddrConflictInd(arg)` | Handle a received report. The first two octets of the buffer are the address (`nlme_nwkStatus_ind_t`). Cancels a pending own report for it, applies the handling above without a new report, and consumes the buffer |
| `tl_zbNwkAddrConflictStatusSend(dstAddr, statusAddr, forceSeqNum)` | Send network status 0x0D for `statusAddr` to `dstAddr` at once. With `forceSeqNum` TRUE the NWK sequence number is 0, as GP requires. Without a free buffer nothing happens |

## 11. PAN ID conflict and network update (3.6.1.13)

Detection, router role: a beacon with the own PAN ID and another extended PAN ID, received while joined. One sighting is not enough. The device has beacon requests sent on its channel (`mac.md` 10) and acts only when the conflict is seen again. At least one request is needed; number and spacing are free. PAN IDs heard meanwhile, up to `PANID_TABLE_SIZE`, form the report. Without a second sighting nothing is reported and the state is cleared.

| Device | Action |
|---|---|
| not the manager | network report to `managerAddr`, with route discovery allowed |
| manager (`managerAddr` is the own address) | choose a new PAN ID |

Manager, on own detection or a report with the own extended PAN ID and type 0:
- New PAN ID random, not 0, not 0xFFFF, not in the report or known locally.
- `zdpNwkUpdateIndCb`, if set, is then called once with the `nwkCmd_nwkUpdate_t` to be sent. TRUE, or no callback: the update proceeds. FALSE: no broadcast, PAN ID and `updateId` unchanged, conflict state cleared, so that a later detection asks again.
- `updateId` grows by 1 with wrap-around. Network update broadcast to 0xFFFF on the old PAN.
- Further reports are ignored until the change is done.

Receiving a network update:
- Checked: extended PAN ID, type 0, count 1. The value of `zdo_af_get_accept_nwk_update_pan_id()`, if neither 0 nor 0xFFFF, must equal the new PAN ID.
- The application is not asked: `zdpNwkUpdateIndCb` fires at the manager only.
- `updateId` is taken only from a frame whose NWK source is `managerAddr`. The broadcast is relayed as usual.

Change: `nwkBroadcastDeliveryTime` ms after sending or receiving the update, the device adopts the new PAN ID; a router does so with MLME-START on the current channel. Then NIB, PIB and beacon payload are updated, the conflict state is cleared, and NLME-NWK-STATUS.indication is given with address 0x0000 and code 0x0F, on which ZDO saves. An end device changes PIB and NIB without MLME-START [STD]. It keeps its parent, address and polling and does not rejoin because of the change; if it missed the update, its polls fail and 9.2 applies. In the ED role a delivery time of 0 means the default (`nwk-tables.md` 1).

## 12. Sequences

### 12.1 Association

1. ZDO has filled the discovery table and requests the join. The joining device picks a candidate, sets its PAN ID in the PIB and requests the association.
2. The parent's NWK checks the permit, finds or makes an address, records an unauthenticated child and answers. MAC keeps the answer for the child's poll.
3. The child's MAC fetches the answer and confirms. The child's NWK records address, network and parent, sets `user_state` to joining and confirms the join. `joined` stays 0.
4. The parent's MAC reports delivery. The parent's NWK gives the join indication; security decides about the device. If the child never fetched the answer, its record times out.

### 12.2 First network key

1. The child waits. ZDO polls for it when the child is an end device; the wait and its limit belong to ZDO (`TRANSPORT_NETWORK_KEY_WAIT_TIME`).
2. The parent's APS hands NWK a data request for the child: radius 1, no route discovery, `securityEnable` FALSE. The key inside is protected by APS. NWK sends the frame straight to the child, indirectly if it sleeps.
3. The child accepts the unsecured frame (`nwk-frames.md` 6.2) and gives it to APS. When the key is active, security tells ZDO, and ZDO completes the start.
4. From then on the child secures all frames. The first one that the parent unsecures correctly ends the unauthenticated state there: an end device becomes a child and is stored in NV, a router becomes a sibling.
5. A router then requests NLME-START-ROUTER, which makes it answer beacon requests, and link status starts. An end device announces itself, after which APS starts the timeout request.
6. Without a key in time ZDO reports the failure and the child is no longer joining. The parent drops its record after `NWK_UNAUTH_CHILD_TABLE_LIFE_TIME`.

### 12.3 Rejoin

1. The device scans for its extended PAN ID and tries candidates in order. PAN ID and channel may have changed since it was last on the network; the beacon tells the current ones.
2. Secured rejoin: the response completes it. The device has the key and is authenticated; the parent takes it as child or sibling at once.
3. Unsecured rejoin (trust center rejoin): request and response are unsecured. The parent records an unauthenticated child, and the key follows as in 12.2.
4. In both cases the short address in the response is the valid one, even if the device asked with another. The device announces itself through ZDO, so that others correct their tables, and an end device asks for its timeout again.
