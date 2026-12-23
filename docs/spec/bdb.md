# BDB base

Sources by kind: SDK headers (bdb.h, zdo_api.h, security_service.h); open SDK BDB implementation (the caller); observed behaviour.

Only start-up helpers belong to the library. Commissioning (steering, formation, finding and binding, touchlink), attributes and application callbacks are open SDK code. The BDB specification was not available; this file is self-contained.

## 1. Exported symbols

| Symbol | nm | Roles |
|---|---|---|
| bdb_linkKeyCfg, bdb_touchLinkPreCfg, bdb_scanCfg, bdb_factoryNewDevCfg, bdb_outgoingFrameCountUpdate, bdb_endDeviceStart | T | ED R C |
| bdb_routerStart | T | R C |
| bdb_coordinatorStart | T | C |

Interfaces. Only bdb_linkKeyCfg is declared in an SDK header (bdb.h). The open BDB code declares the others itself, so the library must match this table. None returns a value.

| Function | Parameters in order |
|---|---|
| bdb_linkKeyCfg | as in bdb.h |
| bdb_touchLinkPreCfg | endpoint (u8), pointer to bdb_commissionSetting_t, pointer to constant zcl_touchlinkAppCallbacks_t |
| bdb_scanCfg | channel mask (u32), scan duration (u8) |
| bdb_factoryNewDevCfg | touchlink enabled (u8), touchlink channel (u8) |
| bdb_outgoingFrameCountUpdate, bdb_endDeviceStart | repower (u8) |
| bdb_routerStart, bdb_coordinatorStart | none |

## 2. Start-up order seen from the application

The application calls zb_init, registers ZDO callbacks and endpoints, then bdb_init(descriptor, settings, callbacks, repower). `repower` is 1 after power-up or reset and 0 after waking from deep sleep. The open bdb_init then:

1. restores security data and calls bdb_linkKeyCfg with the settings and the factory-new state;
2. calls bdb_touchLinkPreCfg when touchlink is built in;
3. calls bdb_scanCfg with primary | secondary channel masks and the BDB scan duration;
4. on a network: bdb_outgoingFrameCountUpdate(repower), then the start function of the role;
5. not on a network: bdb_factoryNewDevCfg, then the initialisation-complete callback.

On a network, bdbInitCb follows the ZDO start confirm, except when bdb_endDeviceStart is called with repower 0.

## 3. Functions

**bdb_linkKeyCfg(settings, factoryNew)**. Sets the distributed-network link key and the Trust Center link key in ss_ib to the keys referenced by the settings. The keys are referenced, not copied, so the settings must persist. The Trust Center link key type is set only when factoryNew is TRUE; otherwise the restored type stays.

**bdb_touchLinkPreCfg(endpoint, settings, callbacks)**. Does nothing when touchlink is disabled. Otherwise marks touchlink in the nodeCommissioningCapability attribute, installs the touchlink key and key type from the settings, sets the touchlink channel in g_bdbCtx, sets the LQI threshold, and registers the touchlink cluster with the given callbacks on the given endpoint.

**bdb_scanCfg(mask, duration)**. Stores the mask as aps_ib channel mask and the duration as the ZDO nwk scan duration. Later library-initiated rejoins use both.

**bdb_factoryNewDevCfg(touchlink enabled, touchlink channel)**. Prepares an idle device: clears aps_ib.aps_use_ext_panid and copies the PIB PAN id to the NIB. A coordinator also becomes designated coordinator and allows Trust Center link key requests. With touchlink enabled the radio is tuned to the touchlink channel with the receiver on, so that scan requests can be heard.

**bdb_outgoingFrameCountUpdate(repower)**. Prevents reuse of outgoing NWK frame counter values.
- repower 0: the counter is taken from retained memory (`drv_pm_deepSleep_frameCnt_get`).
- repower 1: the counter restored from NV is advanced by `SS_UPDATE_FRAMECOUNT_THRES` (1024) and saved at once. The periodic save has the same step, so the value exceeds every value used before.

**bdb_routerStart** (R C). Starts the router on the retained network (zb_routerStart). Result: ZDO start confirm.

**bdb_coordinatorStart** (C). Sets the designated-coordinator flag, allows Trust Center link key requests, then starts like a router.

**bdb_endDeviceStart(repower)** (all roles export it; the ED uses it).
- repower 0: the device is marked joined and authenticated, secured rejoin is selected and BDB state is idle. Nothing is transmitted and no start confirm follows; the application restarts polling.
- repower 1: secured rejoin on the current channel with g_bdbAttrs.scanDuration. Result: ZDO start confirm; the open BDB code decides about retries.

No function reports an error; a start that cannot be queued produces no callback.

## 4. Data written

aps_ib (channel mask, use-ext-PAN id, designated coordinator, authenticated, insecure join), NIB PAN id, ss_ib (link key references and type, touchlink key, Trust Center policy, frame counter), zdo_cfg_attributes scan duration, g_bdbAttrs commissioning capability, g_bdbCtx state and channel.
