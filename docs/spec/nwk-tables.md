# NWK tables, NIB and persistent data

Sources
- SDK headers: `nwk_nib.h`, `nwk_neighbor.h`, `nwk_addr_map.h`, `nwk.h`, `drv_nv.h`, `zb_common.h`.
- Open SDK source: configuration defaults and table storage.
- Standard: R22 3.5.2, 3.6.1.5, 3.6.8, 3.6.10.
- Observed behaviour: Zephyr port, older library.

Marks and terms: see `nwk.md`. Routing, route discovery, route record and broadcast tables are in `nwk-routing.md`.

## 1. NIB (`nwk_nib_t`)

The structure is part of `zb_info_t` and is stored whole in NV, so its layout is fixed by the header. Defaults start from `nwkNibDefault` in the open configuration source; the table lists the effective values.

Fields marked (R) do not exist in the ED role. In that role the open defaults leave `nwkBroadcastDeliveryTime` at 0: NWK must treat 0 as `NWK_BROADCAST_DELIVERY_TIME`.

| Field | Default | Unit and use |
|---|---|---|
| `passiveAckTimeout` (R) | 500000 | µs |
| `linkStatusPeriod` (R) | 15 | s; 0 disables periodic link status |
| `maxBroadcastRetries` (R) | 3 | |
| `maxChildren` (R) | 25 | informative; the limit in force is `TL_ZB_CHILD_TABLE_SIZE` |
| `maxRouters` (R) | per configuration | not used with stochastic addressing |
| `maxSourceRoute` (R) | 8 | relays, at most `NWK_MAX_SOURCE_ROUTE` |
| `concentratorRadius` (R) | 0 | hops; 0 means 2 × `maxDepth` |
| `concentratorDiscoveryTime` (R) | 120 | s; 0 disables repetition |
| `routerAgeLimit` (R) | 3 | link status periods |
| `nwkBroadcastDeliveryTime` | 5000 | ms (the standard uses octet durations) |
| `extPANId` | 0 | |
| `panId` | 0xFFFF | |
| `nwkAddr` | 0xFFFE | no address |
| `managerAddr` | 0x0000 | |
| `txTotal`, `txFail` | 0 | ZDO statistics |
| `transactionPersistenceTime` | 0 | not used; the MAC PIB value is in force |
| `seqNum` | random | next NWK sequence number |
| `depth` | coordinator 0, router 1, ED 0 | set at join |
| `capabilityInfo` | from node descriptor | written by ZDO and at join |
| `addrAlloc` | stochastic | the only supported method |
| `updateId` | 0 | |
| `stackProfile` | 2 | |
| `secAllFrames` | 1 | R22 default of `nwkSecureAllFrames`; not in the default NIB of the SDK, so the stack sets it |
| `allFresh` | from security configuration | not used |
| `maxDepth` | 15 | |
| `reportConstantCost` | 0 | |
| `symLink` | 1 in the router role | |
| `useTreeRouting` | 0 | not supported |
| `useMulticast` | 0 | |
| `isConcentrator` | coordinator 1, else 0 | |
| `uniqueAddr` | 0 | address conflict detection on |
| `timeStamp` | 0 | fill `rxTime` in data indications |
| `leaveReqAllowed` | 1 | |
| `leaveReqWithoutRejoinAllowed` | 1 | |
| `parentInfo` | 0 | parent: supported keepalive methods; ED: what the parent reported |
| `endDevTimeoutDefault` | 8 | `reqTimeoutEnum_t`, 256 min |
| `ieeeAddr` | own | copy of the MAC extended address |

`linkStatusPeriod` may be changed at run time and applies from the next period.

The whole `zb_info_t` is saved by the common module (`NV_MODULE_ZB_INFO`, `NV_ITEM_ZB_INFO`). NWK requests a save when its own address changes because of a conflict or an unsolicited rejoin response. After joining, forming, a PAN ID update or a leave, ZDO/BDB saves.

## 2. Neighbour table

### 2.1 Entry (`tl_zb_normal_neighbor_entry_t`)

| Field | Meaning |
|---|---|
| `addrmapIdx` | index in the address map; this is the only address of the entry |
| `relationship` | `NEIGHBOR_IS_*` |
| `deviceType` | `nwk_deviceType_t` |
| `rxOnWhileIdle` | 0 for a sleepy device |
| `lqi` | running average, 0 = not heard |
| `outgoingCost` | cost the neighbour reports for our signal, 0 = unknown |
| `age` | link status periods since the last sign of life |
| `transFailure` | consecutive unacknowledged transmissions |
| `depth` | network depth |
| `authTimeout` | s left for an unauthenticated child |
| `devTimeout`, `timeoutCnt` | s, end-device timeout and time left |
| `endDevCfg`, `keepaliveRcvd` | 3.6.10 |
| `incomingFrameCnt`, `keySeqNum`, `frameCounterFailCnt`, `receivedFrameCnt` | owned by security; applications read the last two |

The remaining fields are for the implementer. `normalNeighborNum`, `childrenNum` and `additionNeighborNum` in `g_zb_neighborTbl` always equal the number of used entries of each kind. `childrenNum` counts end-device children including unauthenticated ones.

### 2.2 Life cycle

- Created: parent at join; child by association, rejoin or direct join; router neighbour by link status (`nwk-routing.md` 1); from NV at start.
- `lqi`: 0 until a frame of the neighbour has been measured, then the value of that frame, then a slow running average, so that one odd frame does not change a route (3.6.3.1). The weight is free.
- A new child starts with the LQI measured on its association or rejoin request, a parent with that of its beacon. A child or parent found by orphan scan or direct join has no measured frame: `lqi` stays 0 until the first one.
- `outgoingCost` of a new parent or child starts with the own incoming cost of the link (`nwk-routing.md` 1.1), so that routes can be found before the first link status arrives.
- Removed: leave, authentication failure or timeout, end-device timeout, refusal, eviction, or on evidence that an end device has moved to another parent (3.6.2.3): a frame of that end device relayed by someone else, or its device announcement.
- Unauthenticated child: if it is not authenticated within `NWK_UNAUTH_CHILD_TABLE_LIFE_TIME`, its entry, address map entry and NV record are deleted. `authTimeout` is the time left, in s.
- End-device child: deleted with its NV records when `devTimeout` seconds have passed without a keepalive (3.6.10.1). `timeoutCnt` is the time left. No ageing when `devTimeout` is 0.

### 2.3 Functions (all roles)

| Function | Contract |
|---|---|
| `tl_zbNeighborTableInit()` | Empty the neighbour and the discovery table |
| `tl_zbNeighborTableUpdate(entry, delete)` | Insert or overwrite the record with the same `addrmapIdx`. Returns the table entry, or NULL when `lqi` is below `NWK_NEIGHBORTBL_ADD_LQITHRESHOLD` and the record is neither parent nor child nor unauthenticated child, when a new end-device child exceeds `TL_ZB_CHILD_TABLE_SIZE`, or when no place can be made. The caller keeps its own copy |
| `tl_zbNeighborTableDelete(entry)` | Remove the entry and its address map entry. The address map entry stays if its extended address is used by a binding |
| `tl_nwkNeighborDeleteByAddrmapIdx(idx)` | Remove the entry that refers to `idx`; returns 1 if one existed, else 0 |
| `tl_zbNeighborTableSearchFromExtAddr(*shortAddr, extAddr, *idx)` | Entry with this extended address, else NULL. On success writes short address and address map index |
| `tl_zbNeighborTableSearchFromShortAddr(shortAddr, extAddr, *idx)` | Same by short address; writes extended address and index |
| `nwk_neTblGetByShortAddr(shortAddr)`, `nwk_neTblGetByExtAddr(extAddr)` | Entry or NULL, no other output |
| `tl_zbNeighborTableSearchForParent()` | Parent entry or NULL |
| `tl_zbNeighborParentShortAddrGet()` | Parent short address, 0xFFFF without a parent |
| `tl_zbNeighborEntryGetFromIdx(idx)` | The `idx`-th used entry, from 0, else NULL. Order is stable while the table does not change |
| `tl_zbNeighborTableNumGet()` | Used entries |
| `tl_zbNeighborTableRouterValidNumGet()` | Router and coordinator neighbours with `lqi` not 0 |
| `tl_zbNeighborTableChildEDNumGet()` | End-device children, authenticated or not |
| `tl_neighborFrameCntReset()` | Set `incomingFrameCnt` of every entry to 0 (new network key); returns 0 |
| `tl_allChildNodesRemove()` | Remove every end-device child and its NV records |
| `tl_childNodesListGet(startIdx, *t)` | Fill `nwk_childTableInfo_t`: status 0, total children, `startIdx`, and up to `ZBHCI_CHILD_LIST_NUM_MAX` children beginning with number `startIdx`. A `startIdx` at or past the total gives an empty list |

Eviction when the table is full:
- Never evicted: parent, child, unauthenticated child, and a neighbour that is the next hop or destination of a usable route.
- The least useful of the others goes first: a stale or unheard one before one with an unknown outgoing cost, and among equals the weakest link. A neighbour with a known outgoing cost is evicted only when `delete` is non-zero.
- Without a candidate the new record is refused.

Diagnostics counters of the common module for added, removed and stale neighbours and moved children are increased by these events.

### 2.4 Discovery table (`additionNeighborTbl`)

Holds beacons of a scan: PAN ID, extended PAN ID, address, channel, depth, capacities, permit flag, stack profile, update id, LQI and `potentialParent`. Read by BDB, ZDO and touchlink.

| Function | Contract |
|---|---|
| `tl_zbAdditionNeighborReset()` | Empty the table |
| `tl_zbAdditionNeighborTableNumGet()` | Entries |
| `tl_zbAdditionNeighborEntryGetFromIdx(idx)` | Entry `idx` from 0, or NULL |
| `tl_zbAdditionNeighborTableUpdate(entry)` | Store a copy. Same extended PAN ID and same address (short or extended by `addrMode`) replaces the old record. A full table (`TL_ZB_ADDITION_NEIGHBOR_TABLE_SIZE`) gives up a record with greater depth for the new one. Returns `NWK_STATUS_SUCCESS`, or `NWK_STATUS_NEIGHBOR_TABLE_FULL` when nothing was stored |

The entry of a parent that is being tried must survive until that attempt has ended. Other indices and pointers are valid until the next update or reset.

## 3. Address map (`g_nwkAddrMap`)

Pairs of short and extended address. Neighbour, binding and APS tables refer to entries by index; an index stays valid until the entry is deleted. An extended address of all zeros means unknown: a search by it finds nothing, and a function that should return it reports failure instead. A search by a broadcast address finds nothing. `validNum` is the number of used entries.

| Function | Contract |
|---|---|
| `tl_zbNwkAddrMapInit()` | Empty the map |
| `tl_zbNwkAddrMapAdd(shortAddr, extAddr, *ref)` | Record the pair, write its index to `ref`. Returns `NWK_STATUS_SUCCESS` or `NWK_STATUS_NEIGHBOR_TABLE_FULL` |
| `tl_zbNwkAddrMapDelete(idx)` | Release the entry, including its bind mark. Out-of-range or free index: no effect |
| `tl_zbNwkAddrMapEntryGet(orderIndex)` | The `orderIndex`-th used entry from 0, or NULL |
| `tl_idxByShortAddr(*idx, shortAddr)`, `tl_idxByExtAddr(*idx, extAddr)` | 0 and the index, or 0xFF |
| `tl_zbShortAddrByExtAddr(*shortAddr, extAddr, *idx)` | 0 and both outputs, or 0xFF |
| `tl_zbExtAddrByShortAddr(shortAddr, extAddr, *idx)` | 0 and both outputs, or 0xFF. `idx` may be NULL |
| `zb_address_ieee_by_short(short_addr, ieee_address)` | 0 and the address, or 0xFF |
| `tl_zbExtAddrPtrByShortAddr(shortAddr)` | Pointer into the map, or NULL. Valid until the entry changes |
| `tl_zbExtAddrByIdx(idx, extAddr)`, `tl_zbshortAddrByIdx(idx)` | Addresses at a valid index. For an index out of range or free: all 0xFF and 0xFFFF, without access outside the table |
| `tl_addrMappingForBind(bind, idx)` | Set or clear the bind mark; out-of-range index ignored |

Rules of `tl_zbNwkAddrMapAdd`:
- Extended address known: its short address is updated. Another entry holding the same short address is stale: it is deleted together with a neighbour entry that refers to it. With the bind mark it stays and its short address becomes 0xFFFF, so that APS resolves it again.
- Extended address new, short address known with an unknown extended address: the entry is completed.
- Short address known with a different extended address: a second entry is made. Conflict handling is separate (`nwk-join.md` 10).
- Nothing is evicted.

## 4. Persistent records

Module `NV_MODULE_ADDRESS_TABLE`. Multi-octet numbers are little-endian. Several records of one item id coexist; each write appends a record and invalidates the one it replaces.

### 4.1 `NV_ITEM_ADDRESS_FOR_NEIGHBOR`, 12 octets (`zb_addrForNeighbor_t`)

| Offset | Size | Field |
|---|---|---|
| 0 | 2 | short address |
| 2 | 8 | extended address |
| 10 | 1 | depth |
| 11 | 1 | bit 0 receiver on when idle; bits 1-3 device type; bits 4-6 relationship; bit 7 not significant: ignored on read |

Written for: an authenticated end-device child, and the parent of a joined device. Router neighbours are not stored.

**Observation** (compatibility, seen in NV written by the vendor library): existing builds write bit 7 as 0. A record is present when the NV item is valid; no operation may depend on bit 7, or a device loses its parent and children on a firmware update.

| Function | Contract |
|---|---|
| `nwk_nodeAddrInfoStore(arg)` | `arg` is a `zb_addrForNeighbor_t` from `ev_buf_allocate`; the function frees it, so it can be posted as a task. An identical address pair is not written twice. Records that share only one of the two addresses are stale and are removed |
| `nwk_nodeAddrInfoDelete(pAddrNv)` | Delete the record with this extended address and relationship; for an end device also its timeout record. 0 on success, `NV_ITEM_NOT_FOUND` otherwise. The caller must fill `deviceType` |
| `nwk_parentNodeInfoStore()` | Replace the stored parent by the current one. Returns −1 so that it may serve as a one-shot timer callback. BDB calls it after joining |

### 4.2 `NV_ITEM_ED_TIMEOUT`, 12 octets (`zb_addrForEDTimeout_t`)

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | device timeout, s |
| 4 | 8 | extended address |

One record per child that negotiated a timeout. Written after a successful end device timeout request, only if the value changed. It must be applied at restore. Router role.

### 4.3 `NV_ITEM_ADDRESS_FOR_BIND`, 10 octets (`zb_addrForBind_t`)

| Offset | Size | Field |
|---|---|---|
| 0 | 2 | bit mask of binding entries that use the address |
| 2 | 8 | extended address |

| Function | Contract |
|---|---|
| `nwk_bindAddrInfoUpdate(pAddrNv)` | Same address and mask: nothing written, 0. Different mask: replaced, 0; a mask of 0 deletes the record. [OBS] for a new address the record is written and `NV_ITEM_NOT_FOUND` is returned |
| `nwk_bindAddrInfoDelete(pAddrNv)` | Delete the record of this address: 0, or `NV_ITEM_NOT_FOUND` |

### 4.4 Restore

- Neighbour records of a parent or child (whatever bit 7 is) re-create address map and neighbour entries with `lqi` 0, `outgoingCost` 0 and `keepaliveRcvd` FALSE.
- A restored end-device child starts with its stored timeout and a full countdown (3.6.10.8) [STD]; without a stored timeout the default `endDevTimeoutDefault` applies.
- Restoring ignores the LQI threshold. A record that fails the NV check, or that does not fit, is skipped.
- Bind records are consumed when the binding table is restored (APS module).
