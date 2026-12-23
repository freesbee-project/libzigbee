# zbapi: public API and stack initialisation

Sources by kind: SDK headers (zb_api.h, zb_common.h, zdo_api.h, zdp.h, security_service.h, drv_nv.h); open SDK callers (applications, BDB, ZCL); Zigbee PRO R22; observed behaviour.

ED = end device, R = router, C = coordinator, router-class = R and C.

## 1. Exported symbols

nm type T and roles ED R C unless stated. Signatures: zb_api.h; zb_common.h for the initialisation group and the data, except aps_ib (aps_api.h); zdo_api.h for zb_isUnderRejoinMode. RET_ codes: zb_common.h.

- Initialisation: os_init, zb_init, zb_reset, zb_info_load, zb_info_save, tl_stackBusy.
- State and configuration: zb_factoryReset, zb_resetDevice2FN, zb_isDeviceFactoryNew, zb_deviceFactoryNewSet, zb_isDeviceJoinedNwk, zb_getMacAssocPermit, zb_nldeDataDiscoverRouteSet, zb_nldeDataDiscoverRouteGet, zb_apsExtPanidSet, zb_apsChannelMaskSet, zb_apsChannelMaskGet, zb_getDeviceType, zb_getLocalExtAddr, zb_getLocalShortAddr, zb_getParentShortAddr, zb_getNwkAddrByExtAddr, zb_getExtAddrByNwkAddr, zb_nlmeSetLinkStsPeriod, zb_getPollRate, zb_setPollRate, zb_isUnderRejoinMode, zb_rejoinSecModeSet, zb_joinAFixedNetwork, zb_extPanIdRejoin, zb_preConfigNwkKey, zb_bindingTblSearched, zb_macCbRegister, zb_zdoCbRegister.
- Network: zb_endDeviceSyncReq, zb_nwkFormation, zb_routerStart, zb_nwkDiscovery, zb_nwkDiscoveryStop, zb_assocJoinReq, zb_rejoinReq, zb_rejoinReqWithBackOff, zb_directJoinReq, zb_nwkDirectJoinAccept, zb_nlmePermitJoiningRequest, zb_routeDiscReq, zb_nlmeLeaveReq.
- ZDP client: zb_zdoNwkAddrReq, zb_zdoIeeeAddrReq, zb_zdoSimpleDescReq, zb_zdoNodeDescReq, zb_zdoPowerDescReq, zb_zdoActiveEpReq, zb_zdoMatchDescReq, zb_zdoComplexDescReq, zb_zdoUserDescReq, zb_zdoSystemServerDiscoveryReq, zb_zdoBindUnbindReq, zb_zdoEndDeviceBindReq, zb_mgmtPermitJoinReq, zb_mgmtLeaveReq, zb_mgmtNwkUpdateReq, zb_mgmtLqiReq, zb_mgmtBindReq, zb_zdoSendDevAnnance, zb_zdoSendParentAnnce.
- Security: zb_apsmeRemoveDevReq, zb_apsmeRequestKeyReq, zb_apsmeTransportKeyReq, zb_apsmeSwitchKeyReq, zb_tcUpdateNwkKey.
- Data: g_zbInfo (C), aps_ib (C), both zero-initialised; constants (R) g_zero_addr, g_invalid_addr, g_null_securityKey, linkKeyDistributedMaster, touchLinkKeyMaster.

zdo_nlmeChannelShift, declared in zb_api.h, is specified in zdo.md.

aps_ib and g_zbInfo are defined by this module and by no other. The meaning and initial values of the aps_ib fields are in aps.md; APS sets them during its initialisation.

Constant values:

| Name | Value |
|---|---|
| g_zero_addr | 8 octets 0x00 |
| g_invalid_addr | 8 octets 0xFF |
| g_null_securityKey | 16 octets 0x00 |
| `touchLinkKeyMaster` | supplied by the build, not published here; see ss.md 1.1 |
| `linkKeyDistributedMaster` | supplied by the build, not published here; see ss.md 1.1 |

## 2. Initialisation

### 2.1 Order visible to an application

1. os_init(isRetention)
2. zb_init()
3. zb_zdoCbRegister, optionally zb_macCbRegister
4. AF endpoint registration, ZCL registration
5. bdb_init (see bdb.md)
6. main loop runs the task and timer handlers

No callback fires before the main loop runs.

**os_init(isRetention)**. FALSE: event buffers, timers, task queues and zb buffers are initialised. TRUE (RAM kept during sleep): their contents are kept. In both cases the one-second stack clock is started.

**zb_init()**. Required outcomes:
- If `nv_facrotyNewRstFlagCheck` reports an unfinished factory reset, it is completed with `nv_resetToFactoryNew` first.
- A stored zb_info exists: MAC and NWK start from the restored PIB and NIB (warm start), and APS is initialised.
- No usable zb_info: MAC and NWK start with defaults (cold start), APS is initialised, router-class devices install a network key, and the open tl_bdbAttrInit sets BDB defaults. The key is `nwkKeyDefault` if non-zero, otherwise random; it is stored in material slot 0 and is the active key.
- In both cases AF is ready before ZDO, because ZDO uses endpoint 0.

It returns nothing; the outcome is visible through zb_isDeviceFactoryNew and zb_isDeviceJoinedNwk.

**zb_reset()**. Returns the running stack to unjoined defaults: MAC reset, NWK cold start, APS reset, new network key on router-class, Trust Center address cleared, BDB attributes default. The device's own IEEE address must survive. Registered callbacks and endpoints stay. NV is not erased by it.

**tl_stackBusy()** TRUE while the radio or the MAC has a transaction in progress. Used before sleep.

### 2.2 zb_info persistence

g_zbInfo is stored as one NV record: module `NV_MODULE_ZB_INFO`, item `NV_ITEM_ZB_INFO`, content the whole zb_info_t:

| Order | Member | Content |
|---|---|---|
| 1 | macPib | MAC PIB |
| 2 | nwkNib | NWK NIB |
| 3 | touchlinkAttr | touchlink attributes |
| 4 | bdbAttr | BDB attributes |

Sizes and offsets are those of the SDK header. NV framing belongs to the open drv_nv.

zb_info_load() returns the nv_sts_t value: 0 (NV_SUCC) when g_zbInfo was filled; other values mean no usable record. zb_info_save(arg) writes the record; arg is ignored, so it can be posted as a task or run from a timer task. It reports no error. The library saves on channel change, PAN id update and own address change; the open BDB code saves after commissioning.

Security data, neighbours, address map, bindings and groups have separate NV records owned by their modules.

### 2.3 Factory reset

**zb_factoryReset()**.
- Not factory new: the device leaves (NLME-LEAVE for itself, without removing children or rejoining). Completion is that of a self-leave in zdo.md: NV erased, stack reset, zdpLeaveCnfCb with status 0.
- The leave cannot be queued: zdpLeaveCnfCb is called later with status NWK_STATUS_INVALID_REQUEST; nothing is erased.
- Factory new: NV is erased and zdpLeaveCnfCb is called later with status success. The running stack is not reset.

The callback never runs inside the call.

**zb_resetDevice2FN()**. C, or a device that is not joined: the open tl_bdbReset2FN is used (NV reset, zb_reset, BDB re-initialisation), without a leave. Other joined devices: as zb_factoryReset.

zb_deviceFactoryNewSet(x) sets and zb_isDeviceFactoryNew() reads the factory-new state. zb_isDeviceJoinedNwk() reads the joined state.

## 3. Return codes

- u8 network functions return zdo_status_t values, plus RET_ILLEGAL_REQUEST (0x32) when the role does not support the function.
- ZDP client functions return ZDO_SUCCESS when the request was handed over, ZDO_INSUFFICIENT_SPACE without memory. Send failure and missing responses are not reported.
- Security functions return RET_OK or RET_NO_MEMORY.

Role restrictions (RET_ILLEGAL_REQUEST):

| Not available on | Functions |
|---|---|
| C | zb_nwkDiscovery, zb_assocJoinReq, zb_rejoinReq, zb_rejoinReqWithBackOff, zb_directJoinReq |
| ED | zb_nwkFormation, zb_routerStart, zb_nwkDirectJoinAccept, zb_nlmePermitJoiningRequest, zb_routeDiscReq, zb_apsmeRemoveDevReq |
| R C | zb_endDeviceSyncReq, zb_setPollRate |
| ED R | zb_tcUpdateNwkKey |

## 4. Network functions

| Function | Effect | Completion |
|---|---|---|
| zb_nwkFormation(mask, duration) | zdo.md 4.2 | zdpStartDevCnfCb |
| zb_routerStart() | zdo.md 4.3 | zdpStartDevCnfCb |
| zb_nwkDiscovery(mask, duration, cb) | zdo.md 4.4 | cb |
| zb_nwkDiscoveryStop() | cancels it | none |
| zb_assocJoinReq() | zdo.md 4.5 | zdpStartDevCnfCb |
| zb_rejoinReq(mask, duration) | one rejoin, zdo.md 4.6 | zdpStartDevCnfCb |
| zb_rejoinReqWithBackOff(mask, duration) | repeated rejoin, zdo.md 4.6 | zdpStartDevCnfCb on success only |
| zb_directJoinReq(mask, duration) | zdo.md 4.7 | zdpStartDevCnfCb |
| zb_nwkDirectJoinAccept(req) | prepares a child for orphan join | none |
| zb_nlmePermitJoiningRequest(duration) | permit joining for 1..254 s; 0 closes; 0xFF until closed (nwk-join.md 7) | none |
| zb_routeDiscReq(req) | NLME-ROUTE-DISCOVERY; destination, mode, radius, route cache flag as in the request | none |
| zb_nlmeLeaveReq(req) | NLME-LEAVE; own or zero address = leave, other address = remove that child | zdpLeaveCnfCb for self |
| zb_endDeviceSyncReq() | one parent poll; ZDO_NOT_PERMITTED if not joined | zdoNlmeSyncCnfCb |

The request structures are copied; callers keep their memory.

zb_setPollRate(ms): ZDO_NOT_PERMITTED if not joined, otherwise zdo.md 4.11. zb_getPollRate(): current period in ms, 0 when not joined and on R C.

zb_rejoinSecModeSet(mode): REJOIN_SECURITY selects secured rejoin and marks the device authenticated if the security level is non-zero. REJOIN_INSECURITY selects unsecured rejoin and marks it not authenticated, so the network key must be delivered again.

zb_isUnderRejoinMode(): TRUE only while a rejoin is in progress.

zb_extPanIdRejoin(extPanId): sets the extended PAN id to use, marks the device not factory new, selects unsecured rejoin and starts one rejoin on the aps_ib channel mask with the configured nwk scan duration. Completion by zdpStartDevCnfCb.

zb_joinAFixedNetwork(channel, panId, shortAddr, extPanId, nwkKey, tcAddr): installs network parameters without any traffic: MAC channel, PAN id and short address in PIB and NIB, extended PAN id, own IEEE address in the NIB, network key in material slot 0 as the active key, not factory new. The Trust Center address is set only if tcAddr is not NULL, all 0x00 or all 0xFF. The caller starts the network afterwards.

zb_preConfigNwkKey(key, enTransKey): only effective while factory new. Installs the key in slot 0 with sequence number 0 as active key and adds "network key" to the preconfigured key type. enTransKey FALSE: the device counts as authenticated right after association. TRUE: it waits for Transport Key.

## 5. Configuration and lookup

| Function | Behaviour |
|---|---|
| zb_getMacAssocPermit | TRUE while joining is open, that is while `associationPermit` of the PIB (g_zbMacPib) is set; else FALSE. NWK sets the attribute when joining is opened and clears it when joining is closed or expires. Meaningful on R C; the ED library exports the function too, and it gives FALSE there. No side effects |
| zb_nldeDataDiscoverRouteSet, Get | whether data requests may start route discovery |
| zb_apsExtPanidSet | copies into aps_ib.aps_use_ext_panid |
| zb_apsChannelMaskSet, Get | Set as `apsSetChnMsk` (aps.md): a mask with a bit outside channels 11..26 gives APS_STATUS_INVALID_PARAMETER and changes nothing, otherwise APS_STATUS_SUCCESS. Get reads aps_ib |
| zb_getDeviceType | device type of the library's role |
| zb_getLocalExtAddr, zb_getLocalShortAddr | from the PIB |
| zb_getParentShortAddr | short address of the neighbour recorded as parent; 0xFFFF without a parent |
| zb_getNwkAddrByExtAddr, zb_getExtAddrByNwkAddr | address map lookup; 0 = found, 0xFF = not found |
| zb_nlmeSetLinkStsPeriod | link status period in seconds |
| zb_bindingTblSearched(cluster, srcEp) | TRUE if a binding exists for the pair |
| zb_zdoCbRegister | as zdo_zdpCbTblRegister |
| zb_macCbRegister | registers the MAC application callback table; the pointer is stored |

## 6. ZDP client functions

Common contract: dstNwkAddr is the destination; the request is copied and serialised as in zdo.md 5.3; *seqNo receives the TSN; indCb is called for each matching response (zdo.md 5.2) or may be NULL.

Particular cases:

- zb_zdoSystemServerDiscoveryReq: broadcast to 0xFFFD.
- zb_zdoEndDeviceBindReq: sent to binding_target_addr of the request.
- zb_zdoBindUnbindReq(isBinding, ...): sent to the device whose IEEE address is the source of the binding. If that is the own address, the binding table is changed directly and the ZDP status of zdo.md 6.7 is returned; no frame, no callback, *seqNo unchanged. If the address is not in the address map: ZDO_DEVICE_NOT_FOUND.
- zb_mgmtPermitJoinReq: own address = local permit joining only (ED: ZDO_INVALID_REQUEST), *seqNo unchanged. Broadcast = frame sent and also applied locally on R C; no response is expected, indCb is not used. Unicast = sent with callback.
- zb_mgmtNwkUpdateReq: duration 0xFE also changes the own channel after 460 ms. The mask must then hold exactly one channel of 11..26, otherwise ZDO_INVALID_REQUEST and nothing is sent (zdo.md 5.3).
- zb_mgmtLeaveReq: a peer that is itself the target leaves without rejoining, whatever flags are sent (zdo.md 6.12).
- zb_zdoSendDevAnnance: broadcasts Device_annce; always returns RET_OK, also when it could not be sent.
- zb_zdoSendParentAnnce: starts the Parent_annce countdown of zdo.md 5.4; no effect on an ED.

## 7. Security functions

Each copies its request and hands it to security in task context; completion follows the security specification.

| Function | Primitive |
|---|---|
| zb_apsmeRemoveDevReq | APSME-REMOVE-DEVICE.request |
| zb_apsmeRequestKeyReq | APSME-REQUEST-KEY.request |
| zb_apsmeTransportKeyReq | APSME-TRANSPORT-KEY.request |
| zb_apsmeSwitchKeyReq | APSME-SWITCH-KEY.request |

zb_tcUpdateNwkKey (C): starts a network key rotation. The new key is sent as standard network key with sequence number active + 1, NWK-secured; a zero destination address means broadcast. Switch Key follows after the delay owned by security.

## 8. Global data

| Data | Written by |
|---|---|
| g_zbInfo | MAC, NWK, touchlink and BDB through the g_zbMacPib, g_zbNIB and g_bdbAttrs views; zb_info_load |
| aps_ib | APS, ZDO, zbapi, BDB; applications through setters |
