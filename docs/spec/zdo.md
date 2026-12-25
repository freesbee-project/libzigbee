# ZDO: network manager, ZDP client and ZDP server

Sources by kind: SDK headers (zdo_api.h, zdp.h, aps_api.h, nwk.h, zb_buffer.h, security_service.h); open SDK callers (ZDP dispatcher, BDB, ZCL touchlink); Zigbee PRO R22 (05-3474-22) sections 2.4, 2.5, 3.2; observed behaviour of existing builds.

Choices are marked **Choice**, deviations from the standard **Deviation**.

Roles: ED = end device, R = router, C = coordinator. "Router-class" = R and C. Signatures: zdo_api.h and zdp.h; zdo_nlmeChannelShift: zb_api.h. All multi-octet over-the-air fields are little-endian. TSN = ZDP transaction sequence number.

## 1. Exported symbols

| Symbol | nm | Roles |
|---|---|---|
| zdo_nwkAddrIndicate, zdo_ieeeAddrIndicate, zdo_descriptorsIndicate, zdo_activeEpIndicate, zdo_matchDescriptorIndicate, zdo_SysServerDiscoveryIndicate | T | ED R C |
| zdo_endDeviceBindIndicate, zdo_bindOrUnbindIndicate | T | ED R C |
| zdo_mgmtLqiIndicate, zdo_mgmtBindIndicate, zdo_mgmtLeaveIndicate, zdo_mgmtNwkUpdateIndicate, zdo_nwkUpdateNotifyRespSend | T | ED R C |
| zdo_deviceAnnounceIndicate, zdo_parentAnnounceIndicate, zdo_parentAnnounceNotify, zdo_mgmtPermitJoinIndicate, zdo_remoteAddrNotify | T | R C |
| zdo_send_req, zdp_cb_process | T | ED R C |
| zdo_init, zdo_zdpCbTblRegister, zdo_touchLinkCbRegister, zdo_channel_page2num, zdo_ifZdoNwkManagerIdle | T | ED R C |
| zdo_nwkDiscoveryStart, zdo_nwkDiscoveryStop, zdo_nwkAssocJoinStart, zdo_nwkRejoinStart, zdo_nwkRejoinWithBackOff, zdo_nwkRejoinWithBackOffStop, zdo_nwkDirectJoinStart | T | ED R C |
| zdo_nwkFormationStart, zdo_nwkRouterStart, zdo_nwkDirectJoinAccept | T | R C |
| zdo_nlmeForgetDev, zdo_nlmeChannelShift | T | ED R C |
| zdo_af_get_X and zdo_af_set_X for X = accept_nwk_update_channel, accept_nwk_update_pan_id, link_retry_threshold, max_rejoin_backoff_time, mgmtLeave_use_aps_sec, rejoin_backoff_iteration, rejoin_backoff_time, rejoin_duration, rejoin_times, scan_attempts, syn_rate, use_tc_sec_on_nwk_key_rotation | T | ED R C |
| zdo_af_get_nwk_time_btwn_scans, zdo_af_get_permit_join_duration (no setters) | T | ED R C |
| zdo_cfg_attributes | C | ED R C |
| zdoAppIndCbLst, zdoTouchLinkCb | B | ED R C |

zb_isUnderRejoinMode is declared in zdo_api.h and is specified in zbapi.md. zdo_complexDescIndicate and zdo_userDescIndicate are declared but no open caller needs them; they are not provided. zdp_init and the ZDP receive dispatcher are open SDK code, not library code.

## 2. Configuration

zdo_cfg_attributes (zdo_attrCfg_t) is loaded by zdo_init from the open-source default table `zdoCfgAttrDefault`. The library reads it at the time of use, so a changed value affects the next use. Applications may write through the setters; bdb_scanCfg writes the scan duration. The setters store without validation. The getters return the stored value.

| Attribute | Unit | Open default | Use |
|---|---|---|---|
| syn rate | ms | 0 | ED parent poll period; 0 = no polling |
| parent link retry threshold | count | 5 | consecutive parent failures before the ED searches for its parent; 0 disables |
| scan attempts | count | 1 | scans per discovery |
| time between scans | ms | 100 | spacing of repeated discovery scans |
| permit join duration | s | 0 | value for applications |
| rejoin times | count | 5 | attempts per fast-rejoin phase |
| rejoin duration | s | 6 | spacing of fast attempts |
| rejoin backoff time | s | 30 | base backoff; 0 = no backoff phase |
| max rejoin backoff time | s | 90 | upper limit of one backoff wait |
| rejoin backoff iteration | count | 8 | backoffs before the wait resets to base; 0 = never reset |
| accept nwk update PAN id | - | 0 | 0 or 0xFFFF accepts any new PAN id; otherwise only that one (consumed by NWK) |
| accept nwk update channel | - | 0 | 0 or 0xFF accepts any channel; otherwise only that one |
| Mgmt_Leave requires APS security | bool | 0 | section 6.12 |
| TC security on network key rotation | bool | 0 | consumed by security |
| nwk scan duration | exponent | 0 until configured | scan duration for library-initiated rejoins |

zdo_channel_page2num(mask) returns the lowest channel in 11..26 whose bit is set, or 27 if none is.

zdo_init: loads defaults, puts the network manager in idle, and calls the open zdp_init, which registers endpoint 0 with AF.

## 3. Application callbacks

zdo_zdpCbTblRegister stores the pointer to a zdo_appIndCb_t in zdoAppIndCbLst; zdo_touchLinkCbRegister does the same for zdo_touchLinkCb_t in zdoTouchLinkCb. The tables are not copied and must persist. A NULL table or NULL member is skipped. All callbacks run in stack task context. Structures passed to them are valid only during the call and must not be freed by the application.

| Member | Fired when | Roles |
|---|---|---|
| zdpStartDevCnfCb | formation, router start, association join, rejoin or direct join has finished (section 4.8) | all |
| zdpResetCnfCb | NLME-RESET.confirm arrives | all |
| zdpDevAnnounceIndCb | a Device_annce was accepted (6.13) | R C |
| zdpLeaveIndCb | another device left (4.10) | all |
| zdpLeaveCnfCb | this device finished leaving without rejoin, or a factory reset finished | all |
| zdpNwkUpdateIndCb | this device is the network manager, a PAN id conflict was found or reported, and a new PAN id is proposed (in the nwkCmd_nwkUpdate_t argument). Fired by NWK before anything is sent. TRUE or no callback: the conflict is resolved, Network Update is broadcast. FALSE: the resolution is abandoned, nothing is broadcast, the own PAN id and the update id stay, and a later detection may call it again. Never fired for a received Network Update | R C |
| zdpPermitJoinIndCb | Mgmt_Permit_Joining_req processed (6.11) | R C |
| zdoNlmeSyncCnfCb | each NLME-SYNC.confirm | ED |
| zdoTcJoinIndCb | the Trust Center decides on a joining device; FALSE refuses it. Fired by security | C |
| ssTcFrameCntReachedCb | Trust Center outgoing frame counter reaches its limit. Fired by security | C |
| nwkStatusIndCb | NWK status 0x11 (bad frame counter) or 0x12 (bad key sequence number) | all |

Touchlink table: attrClearCb is called when a self-leave without rejoin has cleared the stack state. leaveCnfCb is called afterwards; TRUE means that touchlink has taken over (it goes on with its own join or start): zdpLeaveCnfCb is not fired and ZDO does nothing more.

## 4. Network manager

### 4.1 General rules

- One operation at a time: formation, router start, discovery, association join, rejoin, direct join, energy scan for Mgmt_NWK_Update. zdo_ifZdoNwkManagerIdle is TRUE only when none is running.
- Start calls return zdo_status_t: ZDO_SUCCESS = started, result follows by callback; ZDO_INVALID_REQUEST = busy or precondition missing; ZDO_INSUFFICIENT_SPACE = no buffer. When the return is not success no callback follows.
- Scan arguments: channel mask (bits 11..26) and scan duration exponent 0..14.

### 4.2 Formation (R C): zdo_nwkFormationStart

Information to NWK: channel mask, scan duration, beacon order 15 and superframe order 15 (non-beacon network), battery life extension off, distributed/centralised flag, short address for distributed. NIB capability information is taken from the AF node descriptor. If aps_ib.aps_use_ext_panid is non-zero it becomes the NIB extended PAN id. The beacon neighbour table is cleared.

- C forms a centralised network with address 0x0000.
- R forms a distributed network. If NIB nwkAddr is 0xFFFE a random unicast address (not 0, below 0xFFF8) is chosen; a valid existing address is kept. Address 0 or a broadcast address returns ZDO_NOT_SUPPORTED.

Completion: section 4.8. After success a coordinator configured as concentrator starts many-to-one route discovery (destination 0xFFFC, concentrator radius from the NIB, "no route cache" when the route record table has size 0). The same happens after a successful coordinator router start.

### 4.3 Router start (R C): zdo_nwkRouterStart

Issues NLME-START-ROUTER with the orders above and completes per 4.8. Used after restart with a retained network.

### 4.4 Discovery: zdo_nwkDiscoveryStart / zdo_nwkDiscoveryStop

The request gives channel mask and duration; the callback takes no arguments. Scan attempts 0, time between scans 0, or NULL callback returns ZDO_NOT_PERMITTED. The beacon neighbour table is cleared, then "scan attempts" scans run at the configured spacing; the results accumulate in the table. The callback is called once, after the last scan, and the manager is idle by then. A temporary lack of buffers delays a repeated scan but does not end the discovery.

Stop cancels pending repeats and forgets the callback; a scan already in progress ends without notification.

### 4.5 Association join: zdo_nwkAssocJoinStart

Uses networks found by discovery. NLME-JOIN information: method association, extended PAN id = aps_use_ext_panid, capability information, security disabled. From the accepted request until completion the device counts as not joined.

### 4.6 Rejoin

zdo_nwkRejoinStart(mask, duration): single NWK rejoin. The extended PAN id is aps_use_ext_panid if non-zero, else the NIB value; both zero gives ZDO_INVALID_REQUEST. The rejoin is secured unless aps_ib.aps_use_insecure_join is set. From the accepted request until completion the device counts as not joined.

zdo_nwkRejoinWithBackOff(mask, duration): repeated rejoin. Returns ZDO_INVALID_REQUEST when the manager is busy, no extended PAN id is known, rejoin times is 0, or a backoff procedure is already running.

- First attempt after a random 0..999 ms.
- Fast phase: "rejoin times" attempts, one every "rejoin duration" seconds. The phase lasts times x duration.
- Rejoin duration 0: rejoin times is ignored and the fast phase is exactly one attempt, as the header promises; the backoff wait, if configured, starts at once.
- Backoff phase: a wait of n x "backoff time" seconds, never longer than "max backoff time"; then the next fast phase. n starts at 1 and grows by 1 per backoff. After "backoff iteration" backoffs n returns to 1; with 0 it never resets.
- Backoff time 0: the procedure ends after one fast phase. This holds for rejoin duration 0 too: one attempt, then the end.
- **Choice**: an attempt that falls due while the previous one is still running is counted but not sent.
- **Observation**: existing builds send one more attempt at the start of each backoff wait. The header does not describe it; it is not required.
- During a backoff wait the manager is not busy: a join, a single rejoin, a discovery and network steering are accepted. An accepted join or rejoin ends the procedure.
- Failed attempts are not reported while the procedure runs. Success ends it and is reported per 4.8.

The End Device Timeout Request after a join or rejoin is not sent by ZDO (nwk-join.md 9.2, aps.md).

zdo_nwkRejoinWithBackOffStop cancels the procedure and its timers. Leaving the network also cancels it.

### 4.7 Direct join

zdo_nwkDirectJoinStart(mask, duration) searches for the former parent by orphan scan. Same extended PAN id precondition as rejoin. Failure is reported with status ZDO_NETWORK_LOST.

zdo_nwkDirectJoinAccept(request) (R C) passes an NLME-DIRECT-JOIN request (64-bit address, capability) to NWK, so that the child is accepted when it orphan-scans. Returns ZDO_SUCCESS or ZDO_INSUFFICIENT_SPACE.

### 4.8 Join completion and start confirm

NWK reports: status, short address, extended PAN id, active channel, join method.

- Association or single rejoin failure: start confirm with the NWK status.
- Direct join success: the start is complete at once, without waiting for a key. The poll rate is not touched; after a parent loss (4.11) polling is stopped, and the application or BDB sets it again from the callback.
- ED success by association or rejoin: polling starts at 500 ms. If already authenticated (aps_ib.aps_authenticated) or security level is 0, the start is complete. Otherwise the device waits for the network key.
- R success by association or rejoin: same authentication rule. After an association, an FFD first issues NLME-START-ROUTER; after a rejoin it completes directly.
- Key wait limit: `TRANSPORT_NETWORK_KEY_WAIT_TIME` ms (open configuration, 2000 by default). On expiry the address map and neighbour table are cleared and the start is confirmed with ZDO_NOT_AUTHORIZED.
- Security must inform ZDO when the network key was accepted; ZDO then cancels the wait, marks the device authenticated and completes the start.

zdo_start_device_confirm_t passed to zdpStartDevCnfCb: status, channel, PAN id, short address. On failure the last three are 0.

State before the callback:

| Result | Effects |
|---|---|
| Success, C | joined; Trust Center role set in ss_ib and Trust Center service initialised; not factory new; link status started |
| Success, R | joined; authenticated; insecure-join flag cleared; Device_annce when the device was factory new or has rejoined; not factory new; link status started |
| Success, ED | joined; authenticated; insecure-join flag cleared; Device_annce always; not factory new |
| Failure, R C | if factory new: Trust Center address cleared and not joined; link status stopped |
| Failure, ED | not joined; if factory new Trust Center address cleared; polling and keep-alive stopped |

In every case the NWK user state returns to idle and the beacon neighbour table is cleared before the callback, so the application may start a new operation from it.

### 4.9 Child join (R C)

NWK reports a joining child: 64-bit address, short address, capability, join method, secured-rejoin flag. ZDO adds the address pair to the address map; if the map is full the indication is dropped. **Choice**: the pair is recorded before authentication. ZDO passes to security: both addresses, join method, secured flag and whether the join is through a router that is not the Trust Center.

### 4.10 Leave

Self-leave starts from zb_nlmeLeaveReq, Mgmt_Leave_req, a received NWK Leave or a factory reset. NWK confirms it with address zero or the own address, and with the rejoin flag of the request. Required outcomes:

- From the confirm on, the device takes no further part in the network: no rejoin backoff, link status (R C), polling or keep-alive (ED). NWK user state is "leaving" until the leave is finished.
- The membership ends after a delay that lets pending frames go out: ED 200 ms; R C four times the NIB passive ack timeout (the NIB value is in microseconds; 2000 ms by default).
- With rejoin: a single rejoin on the current channel with the configured nwk scan duration, completing per 4.8. zdpLeaveCnfCb is not fired.
- Without rejoin: network data in NV is erased with `nv_resetToFactoryNew`, but the outgoing NWK frame counter in use survives in NV; the stack is in the state that zb_reset produces and the user state is idle. The application is told only then: touchlink attrClearCb, touchlink leaveCnfCb, zdpLeaveCnfCb, in this order, with status 0 and device address zero. leaveCnfCb returning TRUE suppresses zdpLeaveCnfCb (section 3).

Leave confirm for another device whose status is neither success nor "frame pending": the device is forgotten as below.

Leave indication (another device left; 64-bit address, rejoin flag): an R that is not the Trust Center, when its child left without rejoin and a Trust Center address is known, sends APSME-UPDATE-DEVICE with status "device left". The device is then forgotten and zdpLeaveIndCb is fired.

zdo_nlmeForgetDev(ieee, rejoin):
- C and rejoin FALSE: the device's link key is deleted, even if the address is otherwise unknown.
- Unknown address: nothing more.
- rejoin FALSE: bindings to the device are deleted.
- R C: routes to it are deleted; C also route records.
- Neighbour entry and its NV record are deleted, including the end-device timeout record of a child. A device without neighbour entry loses its address map entry.

### 4.11 ED polling

The poll period is the syn rate attribute. Each period issues NLME-SYNC.request with Track = FALSE; NWK turns it into a MAC data request to the parent. Setting: with receiver on when idle, ZDO_NOT_SUPPORTED; the current rate while already polling, no effect; 0 stops polling; another value restarts the period.

Parent loss: NWK reports "parent link failure" per failed poll or transmission. When the count reaches the parent link retry threshold and BDB is idle, polling stops, the count is cleared and a direct join starts on the current channel. Any sync confirm whose status is neither "channel access failure" nor "no ack" clears the count.

### 4.12 NWK status

| Status | Reaction | Roles |
|---|---|---|
| parent link failure | 4.11 | ED |
| bad frame counter, bad key sequence number | nwkStatusIndCb | all |
| address conflict | address conflict handling in NWK for the given address | R C |
| PAN id update | zb_info saved | all |
| network address update (0x10): own short address changed | Device_annce sent, zb_info saved | all |
| source route failure | route record for the destination deleted, then new many-to-one route discovery | C concentrator |
| many-to-one route failure | new many-to-one route discovery | C concentrator |

When NWK changes this device's own short address after a conflict it must ask ZDO for a Device_annce and save zb_info.

### 4.13 Channel change

zdo_nlmeChannelShift(channel): channels outside 11..26 are ignored. Otherwise the MAC channel has changed on return, and zb_info is saved soon afterwards. No frame is sent. The result is not reported.

## 5. ZDP client

### 5.1 zdo_send_req

Input zdo_zdp_req_t: destination and mode, cluster, payload pointer and length, TSN, response callback, buffer. The frame is sent by AF from endpoint 0 to endpoint 0, profile 0x0000, APS acknowledgement requested, destination short or extended as given. The library does not free the caller's buffer and does not report send failure. For a Device_annce whose announced short address is not the own address, the NWK source is the announced address (alias) with alias sequence number 0; Green Power needs this.

If a callback is given it is registered under the TSN.

### 5.2 Response matching: zdp_cb_process(tsn, buffer)

- Four registrations are held; a fifth replaces the oldest. **Observation**: the replaced callback is not told.
- Matching is by TSN only, not by cluster or responder.
- A registration stays after a response, so a broadcast request can deliver several responses.
- **Choice**: giving a TSN to a new request drops an older registration under the same TSN, so that a wrapped counter cannot reach a stale callback.
- There is no response timeout; an unanswered request gives no callback. Applications use their own timer.
- The callback is synchronous and gets a zdo_zdpDataInd_t (payload starting at the TSN, length, source, cluster, status). The caller frees the buffer afterwards. An unmatched response is ignored.

The TSN is one 8-bit counter starting at 0, incremented per originated request or announcement, wrapping.

### 5.3 Request payloads

First octet of each is the TSN. The matching zb_* functions are in zbapi.md.

| Request | Cluster | Fields after TSN |
|---|---|---|
| NWK_addr_req | 0x0000 | IEEE (8), type (1), start index (1) |
| IEEE_addr_req | 0x0001 | NWK address (2), type (1), start index (1) |
| Node_Desc, Power_Desc, Active_EP, Complex_Desc, User_Desc | 0x0002, 0x0003, 0x0005, 0x0010, 0x0011 | NWK address (2) |
| Simple_Desc_req | 0x0004 | NWK address (2), endpoint (1) |
| Match_Desc_req | 0x0006 | NWK address (2), profile (2), in count (1), in list (2 each), out count (1), out list (2 each) |
| Device_annce | 0x0013 | NWK address (2), IEEE (8), capability (1) |
| System_Server_Discovery_req | 0x0015 | server mask (2) |
| Parent_annce | 0x001F | count (1), IEEE list (8 each) |
| End_Device_Bind_req | 0x0020 | target NWK address (2), source IEEE (8), source endpoint (1), profile (2), in count, in list, out count, out list |
| Bind_req, Unbind_req | 0x0021, 0x0022 | source IEEE (8), source endpoint (1), cluster (2), mode (1), then group (2) for mode 0x01 or IEEE (8) + endpoint (1) for mode 0x03 |
| Mgmt_Lqi_req, Mgmt_Bind_req | 0x0031, 0x0033 | start index (1) |
| Mgmt_Leave_req | 0x0034 | IEEE (8), flags (1): bit 6 remove children, bit 7 rejoin |
| Mgmt_Permit_Joining_req | 0x0036 | duration (1), TC significance (1) |
| Mgmt_NWK_Update_req | 0x0038 | scan mask (4), scan duration (1), then per duration below |

For Match_Desc_req the caller's cluster_list holds the in clusters immediately followed by the out clusters.

Mgmt_NWK_Update_req: duration 0..5 adds scan count (1). 0xFE adds update id (1): the own NIB update id is incremented and sent, and this device changes to the channel of the mask 460 ms later. Peers refuse a mask with several channels (6.16), so the mask must hold exactly one channel of 11..26; otherwise nothing is sent or changed and the caller gets ZDO_INVALID_REQUEST. 0xFF adds the incremented update id (1) and manager address (2). Other values add nothing.

### 5.4 Announcements

Device_annce: broadcast to 0xFFFD with own short address, IEEE address and AF MAC capability. Without a free buffer it is silently omitted.

Parent_annce (R C), R22 2.4.3.1.12: aps_ib.aps_parent_announce_timer is set to `APS_PARENT_ANNOUNCE_BASE_TIMER` (10) plus a random 0..`APS_PARENT_ANNOUNCE_JITTER_MAX` (10, included) seconds and counts down once per second. At 0 the frame is broadcast to 0xFFFC with the IEEE addresses of end-device neighbours, at most 10 per frame. The count field equals the addresses really present. No such neighbour, no frame. If more remain, the timer is set again and the next frame carries the following ones. The first frame ignores the keep-alive state; a further frame leaves out devices from which a keep-alive arrived since the first one. A broadcast Parent_annce from another device restarts a running timer (6.14).

The library starts the countdown only through zb_zdoSendParentAnnce; R22 asks for it after a reboot in the joined and authenticated state, which is the application's or BDB's decision.

## 6. ZDP server

### 6.1 Rules for all handlers

Each `...Indicate` function receives a buffer holding an aps_data_ind_t whose ASDU starts at the TSN. It owns and must free the buffer. It runs in stack task context. A response uses the request cluster | 0x8000, repeats the TSN, goes to the requester's short address, and is sent with APS acknowledgement and without callback. No buffer for the response: no response.

A request shorter than its fixed fields, or whose counts exceed the ASDU length, is dropped without response. **Choice**: this check is required even where existing builds lack it.

"Broadcast" means the request's NWK destination was a broadcast address.

The open dispatcher answers unknown unicast requests with NOT_SUPPORTED, drops unknown broadcasts, and enforces the restricted mode for bind, unbind and leave. These cases never reach the library.

Address-of-interest mismatch status ("mismatch status" below), R22 2.4.4.2: INVALID_REQUEST (0x80) on ED. On R C DEVICE_NOT_FOUND (0x81), but NO_DESCRIPTOR (0x89) for the node, power, simple and match requests when the address is that of an end-device neighbour, because no child descriptors are kept. **Observation**: existing builds answer DEVICE_NOT_FOUND there too.

### 6.2 NWK_addr_req, IEEE_addr_req (R22 2.4.4.2.1, 2.4.4.2.2)

Processed 200 ms after reception. The address of interest is known if it is the own address or that of an end-device neighbour.

| Case | Unicast | Broadcast |
|---|---|---|
| known, type 0 or 1 | SUCCESS | SUCCESS |
| not known | DEVICE_NOT_FOUND | no response |
| type above 1, known | INVALID_REQUEST | no response |
| type above 1, not known | DEVICE_NOT_FOUND | no response |

Response: TSN, status, IEEE (8), NWK address (2); then, only for SUCCESS and type 1 on R C, count (1), start index (1) and child short addresses (2 each). The address pair is present in every response:

| Case | IEEE address | NWK address |
|---|---|---|
| SUCCESS, type 0 | of the device found | of the device found |
| SUCCESS, type 1, even if a child was asked for | own | own |
| DEVICE_NOT_FOUND to NWK_addr_req | as requested | 0xFFFF |
| DEVICE_NOT_FOUND to IEEE_addr_req | all 0xFF | as requested |
| INVALID_REQUEST to NWK_addr_req | as requested | of that device |
| INVALID_REQUEST to IEEE_addr_req | own | own |

**Observation**: for the last row existing builds give the pair of the device asked for; R22 2.4.3.1.2 is followed.

Child list: end-device neighbours in table order, skipping "start index" of them, at most 15. Count is the number of addresses in this frame. A start index past the end gives count 0 followed by the start index. With no children at all the start index field is omitted. An ED answers type 1 with its own pair and no count, index or list.

### 6.3 Node_Desc, Power_Desc, Simple_Desc: zdo_descriptorsIndicate

Broadcast: dropped. Response: TSN, status, NWK address of interest (2), then:

- Node: node descriptor (13) on SUCCESS only.
- Power: power descriptor (2) on SUCCESS only.
- Simple: length (1) and descriptor. Length is 0 on any error.

Address not own: mismatch status. Simple descriptor: endpoint 0 or above 240 gives INVALID_EP (0x82), except that R C accept endpoint 242 (Green Power); an endpoint not registered gives NOT_ACTIVE (0x83). Descriptor content: endpoint (1), profile (2), device id (2), version in the low nibble (1), in count (1), in list, out count (1), out list.

### 6.4 Active_EP_req

Broadcast: dropped. Response: TSN, status, address (2), count (1), endpoint list. Own address: SUCCESS with all registered endpoints in ascending order, endpoint 0 excluded, the Green Power endpoint 242 included. Otherwise mismatch status and count 0.

### 6.5 Match_Desc_req

More than 16 in clusters, or more than 16 in and out together: dropped. Address of interest own or broadcast: evaluated. Otherwise mismatch status, the requested address and count 0; an ED does not answer if the request was broadcast, and R C do not answer a broadcast request with NO_DESCRIPTOR.

An endpoint matches when its profile equals the requested one, or the requested profile is 0xFFFF, and at least one requested in cluster is in its in list or one requested out cluster is in its out list. Up to 8 endpoints, each once; endpoint 242 takes part like any other registered endpoint. Response: TSN, SUCCESS, own address (2), count (1), endpoints. No match: count 0 for a unicast request, no response for a broadcast one.

### 6.6 System_Server_Discovery_req

Response TSN, SUCCESS, mask (2) = own server mask AND requested mask. No response when the result is 0.

### 6.7 Bind_req, Unbind_req: zdo_bindOrUnbindIndicate

A broadcast request is dropped: no change to the binding table, no response (R22 2.4.3.2.2, 2.4.3.2.3).

| Condition | Status |
|---|---|
| source IEEE is not the own address | NOT_SUPPORTED (0x84) |
| source endpoint 0 or 0xFF | INVALID_EP (0x82) |
| mode 0x03 with destination endpoint 0, or a mode other than 0x01 and 0x03 | INVALID_EP |
| binding table full | TABLE_FULL (0x8C) |
| unbind of a missing entry | NO_ENTRY (0x88) |
| other APS failure | NOT_SUPPORTED |
| done | SUCCESS |

Response: TSN, status.

### 6.8 End_Device_Bind_req (R22 2.4.3.2.1)

Served by the coordinator only. R and E answer a unicast request with NOT_SUPPORTED (0x84). Response: TSN, status. **Observation**: existing builds serve it in all roles.

- The first request is held for 20000 ms. No partner in that time: TIMEOUT (0x85) to it.
- Source endpoint 0 or 0xFF: INVALID_EP to the sender, and to the held requester if any; the held request is discarded. Every reply of this section carries the TSN and goes to the address of the requester it answers. **Observation**: existing builds do not do this reliably.
- Second request: profiles differ and neither is the wildcard 0xFFFF, or no output cluster of one is an input cluster of the other: NO_MATCH (0x86) to both.
- Match: SUCCESS to both, then binding is toggled. For each matched cluster (at most 16) the request goes to the binding target address given by the requester owning the output cluster; source is that device's IEEE and endpoint, destination the peer's IEEE and endpoint in mode 0x03. An Unbind_req is sent for the first cluster. If answered NO_ENTRY, Bind_req is sent for every matched cluster; otherwise Unbind_req for the remaining ones. One request is outstanding at a time; the next follows the response.
- After completion or error a new procedure can start.

### 6.9 Mgmt_Lqi_req

Broadcast: dropped. Response: TSN, SUCCESS, total entries (1), start index (1), count in this frame (1, at most 2), records of 22 octets:

| Offset | Size | Field |
|---|---|---|
| 0 | 8 | extended PAN id |
| 8 | 8 | IEEE address |
| 16 | 2 | NWK address |
| 18 | 1 | bits 0-1 device type, 2-3 receiver on when idle, 4-6 relationship |
| 19 | 1 | bits 0-1 permit joining, always 2 (unknown) |
| 20 | 1 | depth |
| 21 | 1 | LQI |

### 6.10 Mgmt_Bind_req

Broadcast: dropped. Same header as 6.9, at most 2 records per frame: own IEEE (8), source endpoint (1), cluster (2), mode (1), then group (2) for mode 0x01 or IEEE (8) and endpoint (1) for mode 0x03.

### 6.11 Mgmt_Permit_Joining_req (R C)

Duration 0xFF is treated as 0xFE. TC significance is ignored and treated as 1. NLME-PERMIT-JOINING is requested with the duration. Unicast is answered with TSN, SUCCESS; broadcast is not answered. A coordinator whose policy forbids remote Trust Center policy change (`SS_ALLOW_REMOTE_TC_POLICY_CHANGE`) answers INVALID_REQUEST and does not change joining. zdpPermitJoinIndCb is called with the duration after the mapping of 0xFF, for a refused request too.

### 6.12 Mgmt_Leave_req (R22 2.4.3.3.5)

ASDU length other than 10: dropped. A broadcast request: dropped (R22 3.6.1.10.3.1). An ED accepts the request only if the MAC sender is its parent, otherwise drops it.

Target zero or own address ("self") follows R22 3.6.1.10.3.1 as well: a C drops the request; an R drops it when `leaveReqAllowed` in the NIB is FALSE. Dropped means no leave and no response. **Observation**: existing coordinators answer NOT_SUPPORTED.

| Condition, first match | Status |
|---|---|
| APS security required by configuration and absent | NOT_AUTHORIZED (0x8D) |
| self, accepted | SUCCESS |
| target is an end-device neighbour | SUCCESS |
| other target | 0xC8 (`NWK_STATUS_UNKNOWN_DEVICE`) |

Response: TSN, status, sent before the leave. On SUCCESS NLME-LEAVE is issued 100 ms later:

| Target | Address | Remove children | Rejoin |
|---|---|---|---|
| self | own | FALSE | FALSE, whatever was received (R22 2.4.3.3.5) |
| child | as received | as received | as received |

**Observation**: existing builds pass the received flags for self too, so that Mgmt_Leave_req with the rejoin bit makes the device rejoin. Here it leaves without rejoin. Leave with rejoin remains available through the NWK Leave command and zb_nlmeLeaveReq.

### 6.13 Device_annce (R C)

Payload as in 5.3. Two checks may end the processing before anything is changed:

- NWK address conflict detection for the pair (`tl_zbNwkAddrConflictDetect`). TRUE: a conflict is being handled and the buffer has been taken over.
- `g_gpDeviceAnnounceCheckCb`, if not NULL. TRUE: Green Power claimed the announcement; it is discarded.

An accepted announcement has these results, all in place when zdpDevAnnounceIndCb is called:

- The address map holds the new pair (R22 2.4.3.1.11).
- Routes to the announced address are gone; on C also its route record.
- If the announcer was recorded as an end-device neighbour, but the MAC sender of the frame is not the announced address, it has another parent now: its child record is gone from neighbour table and NV.
- A C that is concentrator starts many-to-one route discovery.

### 6.14 Parent_annce, Parent_annce_rsp (R C)

zdo_parentAnnounceIndicate, R22 2.4.3.1.12 and 2.4.4.2.22:

- Broadcast request while the own announce timer (5.4) is not 0: the timer is set to a new base + random value at once.
- The rest is done 1000 ms + (random 0..31) x 50 ms after reception. More than 10 entries: ignored.
- A listed address that is an own end-device neighbour with keep-alive received (`keepaliveRcvd`) is put in the response. Without keep-alive received, the neighbour entry and its NV record are removed instead.
- Response 0x801F, unicast: TSN, SUCCESS, count (1), addresses, at most 9 per frame. If 10 match, a further frame with the same TSN carries the last one; it may follow at once. No match, no response.

NWK must expose keep-alive reception per child: `keepaliveRcvd` is FALSE after start-up and TRUE from the first keep-alive.

zdo_parentAnnounceNotify(buffer): handles a received response. On SUCCESS with non-zero count, each listed address that is an end-device neighbour is removed from neighbour table and NV. A count larger than the addresses present: ignored. The buffer is not freed; the dispatcher does that.

### 6.15 zdo_remoteAddrNotify (R C)

Handles received NWK_addr_rsp and IEEE_addr_rsp before the client callback. On SUCCESS the address pair is added to the address map. The buffer must be neither changed nor freed.

### 6.16 Mgmt_NWK_Update_req (R22 2.4.3.3.9)

| Scan duration | Behaviour |
|---|---|
| 0..5, count 1..5 | energy scan on the mask, run "count" times, then Mgmt_NWK_Update_notify |
| 0..5, count 0, or manager busy | NOT_SUPPORTED |
| 0..5, count above 5 | INVALID_REQUEST |
| 6..0xFD | INVALID_REQUEST |
| 0..5, no channel of 11..26 in the mask | INVALID_REQUEST |
| 0xFE | channel change |
| 0xFF | aps_ib channel mask and NIB manager address stored; no response |

**Observation**: R22 allows a count of 0 or 1 only; existing builds accept up to 5 and send one notify after the last scan. That is kept. Error replies are TSN and status only, and only for a unicast request. A broadcast scan request is dropped (R22 step 5a).

Channel change: the mask must hold exactly one channel, and that in 11..26; several channels or none: INVALID_REQUEST, nothing changed (R22 step 3a, 3b). The channel must also be allowed by the "accept channel" attribute (0, 0xFF or equal to it); otherwise INVALID_REQUEST. When accepted, the received update id is stored and no response is sent. An ED rejoins on the new channel with the configured nwk scan duration. R C change channel 46 ms later: MAC channel and PIB value, transmit statistics cleared, zb_info saved. **Observation**: existing builds take the lowest of several channels.

0xFF: ignored when the Trust Center address is not all 0xFF (centralised network) and the received manager address is not 0x0000.

zdo_nwkUpdateNotifyRespSend(buffer): called once, with the result of the last scan; sends 0x8038 to the requester: TSN, status, scanned channels (4, the mask of the request), total transmissions (2), transmission failures (2), count (1), energy values (1 each, ascending channel). Takes the buffer. ZDO keeps requester address, TSN and mask from the request.

The buffer starts with nlme_edScan_cnf_t:

| Offset | Size | Content |
|---|---|---|
| 0 | 1 | status of the scan |
| 1 | up to 16 (`MAX_ED_SCAN_RESULTS_SUPPORTED`) | edList: one energy octet per scanned channel, ascending channel number, without gaps for channels that were not requested |

The structure has no count. The number of valid values, and the count sent, is the number of channels 11..26 in the requested mask. If the status is not success, count is 0 and no values follow. Transmission counters are `txTotal` and `txFail` of the NIB; sending the notification does not clear them.

## 7. Information exchanged with other layers

| Peer | To the peer | From the peer |
|---|---|---|
| NWK | NLME requests: formation, discovery, join, direct join, start router, permit joining, leave, sync, energy scan, route discovery, reset; link status start and stop; keep-alive stop (ED) | the matching confirms (energy scan: 6.16); join, leave and NWK status indications; own address changed; keep-alive reception per child |
| APS | bind and unbind; data send through AF; APSME-UPDATE-DEVICE data | received ZDP frames through AF; bind results |
| Security | child joined; device forgotten; Trust Center start; key wait started or expired; save frame counter | network key accepted; Trust Center join decision |
| MAC | channel | current channel, transmit statistics |

NLME requests are carried in zb_buf_t buffers. The receiving layer owns the buffer and may return it with the confirm.

## 8. Timers

| Timer | Value | Roles |
|---|---|---|
| address request processing | 200 ms | all |
| Mgmt_Leave to NLME-LEAVE | 100 ms | all |
| End_Device_Bind wait | 20000 ms | C |
| channel change after own request | 460 ms | all |
| channel change after received request | 46 ms | R C |
| Parent_annce countdown | 10 + 0..10 s | R C |
| Parent_annce processing | 1000 + (0..31) x 50 ms | R C |
| network key wait | TRANSPORT_NETWORK_KEY_WAIT_TIME ms | ED R |
| leave completion | 200 ms ED; 4 x passive ack timeout R C | all |
| poll after join | 500 ms | ED |
| rejoin start jitter | 0..999 ms | ED R |
| rejoin and discovery spacing | section 2 | ED R |
