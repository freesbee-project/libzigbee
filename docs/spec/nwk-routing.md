# NWK routing, link status, broadcast

Sources
- SDK headers: `nwk.h`, `nwk_neighbor.h`, `nwk_ctx.h`, `mac_phy.h`, `drv_radio.h`.
- Open SDK source: configuration defaults, LQI to cost mapping.
- Standard: R22 3.6.3, 3.6.5, 3.6.6.
- Observed behaviour: Zephyr port, older library.

Marks and terms: see `nwk.md`. Everything here is for the router role unless noted. Tree routing is not supported.

## 1. Link status and link cost

### 1.1 Cost

- The incoming cost of a neighbour is `rf_lqi2cost` of its average `lqi`; the mapping depends on the chip and yields 1, 2, 3, 5 or 7.
- The outgoing cost is what the neighbour reports in its link status; 0 means unknown.
- With `reportConstantCost` set the reported incoming cost is 7.

### 1.2 Sending

| Function | Contract |
|---|---|
| `tl_zbNwkLinkStatusStart()` | Send at once, then periodically. Calling it again restarts the period. ZDO calls it whenever a router or coordinator becomes operational, including after a restore from NV [PORT] |
| `tl_zbNwkLinkStatusStop()` | Stop. Called on leave and failed start |
| `tl_zbNwkSendLinkStatus()` | Send one report now, without changing the period |

- Period: `linkStatusPeriod` seconds plus a small random jitter (3.6.3.4.1), new for each period; its size is free and small against the period. 0 means only the immediate report.
- At each period a joined device first ages its neighbours (1.4), then sends. A device that is not joined does neither.
- Content: every router and coordinator neighbour with `lqi` not 0, ascending by short address.
- As many entries per frame as fit: 26 with NWK security (127 octets less 11 MAC, 16 NWK header, 18 security, 2 command octets, at 3 octets each). If more are needed, further frames follow, the first entry of each repeats the last entry of the one before, and the first and last flags are set accordingly.
- Without neighbours one frame with zero entries and both flags is sent.
- One transmission, no retry, no broadcast record.

### 1.3 Receiving

- Length must match the entry count, otherwise malformed.
- Known sender: `age` 0; device type coordinator if its address is 0x0000, else router.
- Unknown sender: a neighbour entry (sibling, receiver on) is created if the IEEE address is known from the header or the address map. A frame from the coordinator that lists this device may evict a better-ranked neighbour (`nwk-tables.md` 2.3).
- Own address listed: `outgoingCost` of the sender becomes the listed incoming cost.
- Own address inside the range covered by the frame but not listed: `outgoingCost` becomes 0, unknown (3.6.3.4.2) [STD]. The range is open below with the first flag, above with the last flag.
- Outside the range: only `age` changes.

### 1.4 Ageing

- Each period `age` of every non-ED neighbour grows by 1. At `routerAgeLimit` the neighbour is stale: `outgoingCost`, `lqi`, `transFailure` and `age` become 0, and routes to it or through it are removed [PORT].
- A stale neighbour may be evicted.

## 2. Routing table (`g_routingTab`)

| Field | Meaning |
|---|---|
| `dstAddr` | destination or group; 0xFFFE with inactive status = free entry |
| `nextHopAddr` | next hop |
| `status` | `nwk_routeState_t` |
| `manyToOne`, `noRouteCache`, `routeRecordRequired`, `groupIdFlag` | 3.6.3.2 |
| `transFail` | consecutive failures |
| `residCost` | cost to the destination |
| `forgetCnt` | s since creation or refresh, stops at 255 |

- Usable: active, or validation underway; using the latter makes it active.
- `forgetCnt` grows each second for active entries that are not many-to-one.
- A new destination in a full table takes the place that costs least to lose: an unusable entry first, then one whose destination can be reached directly as a neighbour, then the one unused for the longest time. Entries with a running discovery and many-to-one routes are taken last.
- A new entry is created only when `joinAccept` is set (`nwk.md` 3.1).
- Entries leave the table when discovery fails, on link failure, when the next hop goes stale, on address conflict, on a device announcement with that address, and when ZDO forgets the device.

## 3. Choosing the next hop

For a unicast that is not for this device, the first applicable row decides:

| Case | Action |
|---|---|
| own request with `unicastSkipRouting` | send to the destination |
| the frame carries a source route | follow it (5.4) |
| the destination is an own child, authenticated or not, end device or joining router | send to it, indirectly if it sleeps |
| coordinator, a route record for the destination exists, radius above 1 | send with a source route (5.3) |
| the destination is a neighbour with known `outgoingCost`, the larger of both costs below `NWK_NEIGHBOR_SEND_OUTGOING_THRESHOLD` | send to it |
| a usable route exists | send to its next hop |
| discover route is set and the frame can be queued | queue it; start discovery unless one for this destination is running |
| none | own frame: `NWK_STATUS_ROUTE_ERROR`; relayed frame: dropped, network status 0x00 to its source |

A joining child is reachable only through its parent and has no route yet; without the child row the first network key could not be delivered.

[DEV] The route record precedes the routing table, whereas 3.6.3.3 checks the routing table first. A concentrator thus always prefers a recorded route.

When relaying: if the chosen route leads back to the MAC sender, the route is deleted and the search is repeated without it. The relayed-unicast counter grows with each relayed frame.

## 4. Route discovery

### 4.1 Discoveries in progress

A discovery is identified by the request originator and the request identifier and lasts 10 s (nwkcRouteDiscoveryTime). While it lasts the device knows the cheapest way back to the originator and the cheapest reply seen (Table 3-68). The implementation chooses how many run at once; requests relayed for others count too, so it must be several. Without room an own discovery fails and a received request is dropped.

### 4.2 NLME-ROUTE-DISCOVERY.request

| `dstAddrMode` | Meaning |
|---|---|
| `ZB_ADDR_NO_ADDR` | many-to-one; `noRouteCache` selects option 2 instead of 1 |
| `ZB_ADDR_16BIT_MULTICAST` | route to a group |
| `ZB_ADDR_16BIT_DEV_OR_BROADCAST` | route to a device |

Confirm `nlme_routeDisc_cnf_t`:

| Condition | `status` | `nwkStatusCode` |
|---|---|---|
| device cannot route, or many-to-one while `isConcentrator` is 0 | `NWK_STATUS_INVALID_REQUEST` | `NWK_COMMAND_STATUS_NO_ROUTING_CAPACITY` |
| broadcast destination in device mode | `NWK_STATUS_INVALID_REQUEST` | `NWK_COMMAND_STATUS_MANY_TO_ONE_ROUTE_FAILURE` |
| own address or own group | `NWK_STATUS_SUCCESS` | 0 |
| no table space | `NWK_STATUS_ROUTE_ERROR` | `NWK_COMMAND_STATUS_NO_ROUTING_CAPACITY` [STD]; 0 was seen |
| discovery started | `NWK_STATUS_SUCCESS` | 0 |

[DEV] The confirm is posted when the discovery starts, whereas the standard waits for its result (3.2.2.33.3). ZDO must not take success as proof of a route.

### 4.3 Originating

- New identifier (own counter + 1), path cost 0, route entry in state discovery underway (an active entry stays active).
- Radius: request value, 0 means 2 × `maxDepth`; many-to-one uses `concentratorRadius` with the same meaning of 0.
- First transmission at once, then `NWKC_INITIAL_RREQ_RETRIES` repeats every 254 ms (nwkcRREQRetryInterval). A many-to-one request is not repeated.
- The multicast option is set only for a group (3.4.1.3.1) [STD]. [OBS] existing builds were seen to set it for device addresses too. To work with them, a receiver that is not a member of the group also compares the address with its own and its children's [DEV].
- Destination IEEE address included when known.
- A concentrator repeats the many-to-one request every `concentratorDiscoveryTime` seconds. ZDO starts the first one.

### 4.4 Receiving a route request

Link cost to the sender:
- With `symLink`, or for many-to-one: the larger of incoming and outgoing cost. The request is dropped if the sender is not a neighbour or its outgoing cost is 0 (3.6.3.5.2). [OBS] an ordinary request from an unknown neighbour was seen accepted with cost 7; the standard is chosen [STD].
- Otherwise the incoming cost.
- A cost above `NWK_COST_THRESHOLD_ONEHOP` drops the request.

Then:
- Own request coming back: dropped.
- Known originator and identifier with a cost not lower than recorded: dropped. Lower: sender and cost are replaced.
- `symLink` and unicast: create or refresh the route to the originator through the sender, active.
- Many-to-one: create or refresh the route to the originator; set `manyToOne`, `noRouteCache` from option 2, and `routeRecordRequired`. No reply. Relay.
- Destination is this device, one of its end-device children (sleepy or not) [STD], or a group it belongs to: send a route reply. The responder address is the requested address.
- Otherwise relay if the radius allows, with the accumulated cost, and note discovery underway for the destination.

Relay timing: first transmission after 2 × R ms, R random from nwkcMinRREQJitter (2) to nwkcMaxRREQJitter (128); then `NWKC_RREQ_RETRIES` repeats every 254 ms. A better request replaces the waiting one. [OBS] one more repeat was seen; the standard count is chosen [STD].

IEEE addresses in requests and replies are learned and checked for conflicts.

### 4.5 Route reply

- Sent to the recorded best sender with the link cost of that hop as path cost. Radius 2 × `maxDepth`, reduced by one per hop but never below 1.
- Received by the originator: needs a discovery entry and a route entry, otherwise dropped. First reply: next hop is the sender, state active (group: validation underway). Later reply: accepted only if cheaper. Queued frames may leave at once.
- Received by an intermediate device: dropped without a discovery entry or if not cheaper than recorded. Else the route to the responder is set through the sender, and a new reply goes to the recorded sender with the hop cost added. With `symLink` the route to the originator is refreshed too.

### 4.6 Expiry of a discovery entry

| Route state, own discovery | Result |
|---|---|
| active | remaining queued frames are sent |
| validation underway | send a queued frame, or network status 0x0A for the group |
| anything else | route entry removed, queued frames fail with `NWK_STATUS_ROUTE_DISCOVERY_FAILED` |

For a foreign discovery an entry still in discovery underway is removed.

## 5. Many-to-one and source routing

### 5.1 Route record

- Sent to the concentrator before an own data frame when the route to it is many-to-one and `routeRecordRequired` is set.
- Sent before relaying a data frame of an own end-device child whenever the route is many-to-one (3.6.3.5.4) [STD]. It may be omitted for a child that has already received source routed frames from that concentrator.
- `routeRecordRequired` stays set until a source routed frame from the concentrator shows that the record arrived (5.4), and always while `noRouteCache` is set [STD]. [OBS] it was seen cleared as soon as the record was sent, which loses the route when the record is lost.
- Own frame: empty relay list. For a child: the list holds the own address, and the NWK source is the child.
- A relay appends its own address if the count is below `maxSourceRoute` and the frame has room; otherwise it drops the command without an error report. Failure to deliver is not reported.
- The destination stores the record if `isConcentrator` is set and it keeps a record table (coordinator role).

### 5.2 Route record table (`g_routeRecTab`, coordinator)

One entry per device: address, relays in the order received, count, `forgetCnt` in s. A new record replaces the old one. A full table drops the entry with the largest `forgetCnt`. Records with more than `NWK_MAX_SOURCE_ROUTE` relays are ignored. Records of a device, and records passing through a failed relay, are deleted on failure.

### 5.3 Sending a source routed frame (3.6.3.3.1)

- Relay list with the relay nearest to the destination first, which is the received order of the record. Relay index = count − 1. MAC destination = last list entry.
- [OBS] with an empty relay list the frame goes straight to the destination and still carries a source route field with count 0. The standard omits the field. Receivers must accept both; the implementation should omit it [STD].

### 5.4 Relaying a source routed frame (3.6.3.3.2)

- Destination is an own end-device child: send to it.
- Index 0: send to the destination.
- Else: reduce the index by 1 and send to the relay now at the index.
- An index not below the count (count not 0) is malformed.
- At a relay and at the destination, the route entry for the frame's source loses `routeRecordRequired`, unless `noRouteCache` is set.

## 6. Route maintenance

A route has failed when its failure count exceeds the threshold (`nwk-frames.md` 5.3).

| Failed frame | Local effect | Report |
|---|---|---|
| source routed, sent by the coordinator itself | delete records that use the failed hop | none |
| source routed, relayed | none | network status 0x0B to the frame's source, with the frame's destination |
| over a many-to-one route | route inactive | network status 0x0C addressed to the concentrator, with the frame's source, through a router neighbour that is neither the frame's sender nor the failed hop |
| over an ordinary route, relayed | route inactive | network status 0x02 to the frame's source, with the frame's destination |
| over an ordinary route, own frame | route inactive | confirm carries the MAC status |

A network status command that fails is never reported.

Receiving a network status command:
- Broadcast: relay as a broadcast and process.
- 0x01 or 0x02 for this device or its end-device child: the route to the reported address becomes inactive. For a child the frame is relayed to it.
- 0x0C in transit: if the own route to the concentrator points back to the sender, delete it. Forward to the concentrator directly if it is a good neighbour, by the route if one remains, else to another router neighbour, avoiding the sender. The radius limits the number of hops.
- For this device: post NLME-NWK-STATUS.indication with the reported address and code.
- ED role: always the indication.

## 7. Broadcast (3.6.5) and multicast

### 7.1 Record (`g_brcTransTab`)

- Key: NWK source and sequence number. Life: at least `nwkBroadcastDeliveryTime` (5 s by default), with 1 s resolution never shorter. A record whose frame is still being repeated is not released.
- No record for link status, route requests, and own broadcasts of radius 1.
- Table full: own frame is confirmed with `NWK_STATUS_BT_TABLE_FULL`; a received frame is dropped, neither relayed nor delivered.
- ED role: a receiver-on device suppresses duplicates with records of its own, about as many as `NWK_BRC_TRANSTBL_NUM`; the open table does not exist in this role. A receiver-off device needs none (3.6.5). An end device never relays.

### 7.2 Receiving

- Known record: note the MAC sender as having relayed, then drop. Only known neighbours that are not end devices count.
- New record: deliver to APS or process the command at once, then relay if the decremented radius is above 0.
- Relay delay: random, at most `NWK_BRC_JITTER` ms. It may be minimal if the frame arrived as MAC unicast from an own end-device child, since no neighbour has the frame yet.
- MAC destination of a relay is 0xFFFF, without acknowledgement.

### 7.3 Repeats

- After each `passiveAckTimeout` the frame is sent again unless every router and coordinator neighbour has been heard relaying it, up to `maxBroadcastRetries` repeats after the first transmission [PORT]. Stale neighbours are not waited for. While no router neighbour is known, all repeats are made, because an unknown one may be in range.
- With `NWK_BRC_PASSIVE_ACK_ENABLE` FALSE all repeats are made.
- Passive acknowledgement applies to destinations 0xFFFF, 0xFFFD and 0xFFFC.
- If no buffer or timer is available for the repeats, the first transmission stands alone.

### 7.4 Sleepy children

A broadcast to 0xFFFF is also sent indirectly to every sleepy end-device child except the one it came from [PORT]. The copies are spread over time so that they exhaust neither the packet buffers nor the indirect queue. The pace is free, but all copies should be queued within one `passiveAckTimeout`.

### 7.5 Multicast (3.6.6)

- Used only when `useMulticast` is set; otherwise APS sends group frames as NWK broadcasts.
- Member mode: transmitted like a broadcast, with a record. Members deliver it and relay with the non-member radius restored to its maximum. Non-members relay while the non-member radius is above 0, reducing it by 1; the value 7 means unlimited and is not reduced.
- Non-member mode: routed to the group like a unicast by the routing table entry with the group flag; the first member turns it into member mode.

## 8. Sequences

### 8.1 Route repair

1. A next hop stops acknowledging. After the tolerated number of failures the route is inactive and the neighbour's outgoing cost unknown (`nwk-frames.md` 5.3).
2. The device where this happens does not search a new route for the lost frame. If the frame is its own, the confirm carries the MAC status and APS decides about a retry. If it is relayed, the source gets network status 0x02 with the frame's destination.
3. The source makes its route to that destination inactive and tells ZDO.
4. The next frame to the destination, normally the APS retry, finds no usable route. With discover route set it waits, a route request goes out, and the reply restores the route in every device on the path. The waiting frame is then sent.
5. No reply within the discovery time: the frame is confirmed with `NWK_STATUS_ROUTE_DISCOVERY_FAILED`.
6. Many-to-one and source routes are not repaired by NWK. The concentrator is told (0x0C or 0x0B), ZDO starts a new many-to-one request, and later traffic brings new route records.

Repeated failures must not flood the network: at most one discovery per destination runs at a time.

### 8.2 Broadcast delivery

1. The originator makes a record, sends the frame to MAC 0xFFFF and confirms the first transmission to APS. An end device hands the frame to its parent instead.
2. Each router that has no record of it makes one, passes the frame up if the broadcast address includes it, and relays it after the jitter with the radius reduced by one.
3. Hearing a neighbour relay the frame is its acknowledgement. The frame is repeated until all known router neighbours are heard or the repeats are used up; with none known, all repeats are made.
4. Frames for 0xFFFF also go to each sleepy child, which collects them by polling. Frames for 0xFFFD and 0xFFFC do not.
5. Later copies are recognised by the record until it expires. The originator's own frame coming back is such a copy, not an address conflict.
