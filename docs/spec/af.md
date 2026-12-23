# AF: application framework data path

## 0. Sources

- SDK headers: `zb_af.h`, `aps_api.h`, `ev_buffer.h`, `zb_buffer.h`.
- Open SDK sources: endpoint registry and descriptors, ZCL layer, applications (as callers and callback owners).
- Standard: Zigbee specification 05-3474-22, clauses 2.2.4.1, 2.2.8.4, 2.3.
- Observed behaviour of existing stacks, stated as observations.
- Project decisions, stated as requirements.

## 1. Symbols

| Symbol | Kind | Roles |
|---|---|---|
| `af_dataSend` | function | ED R C |
| `af_dataCnfHandler` | function | ED R C |
| `af_aps_data_entry` | function | ED R C |
| `af_aps_data_fragment_entry` | function | ED R C |

All other functions declared in `zb_af.h` (registration, descriptors, matching) are provided by the open SDK source and must not be defined in the library. The data path obtains endpoints from them: `af_epDescriptorGet`, `af_availableEpNumGet`, `af_zdoSimpleDescriptorGet`.

Signatures: `zb_af.h`. There is no role difference in this module.

## 2. `af_dataSend(srcEp, pDstEpInfo, clusterId, cmdPldLen, cmdPld, apsCnt)`

Sends an application payload. May be called from application or ZDO task context, not from an interrupt. The payload is copied; the caller keeps its memory.

### 2.1 Parameters

| Parameter | Meaning |
|---|---|
| `srcEp` | source endpoint; 0 for ZDO |
| `pDstEpInfo->dstAddrMode` | `aps_dst_addr_mode`: 0 binding, 1 group, 2 short, 3 IEEE; any other value behaves as binding |
| `pDstEpInfo->dstAddr`, `dstEp` | destination for modes 1..3 |
| `pDstEpInfo->profileId` | profile identifier in the frame |
| `pDstEpInfo->txOptions` | `aps_tx_options` |
| `pDstEpInfo->radius` | hops; 0 = NWK default |
| `pDstEpInfo->useAlias`, `aliasSrcAddr`, `aliasSeqNum` | NWK alias, passed on unchanged |
| `apsCnt` | output: APS counter assigned to the frame |

NWK security is requested unless `APS_TX_OPT_DISABLE_NWK_KEY` is set. NWK may still send unsecured when the device has no network key.

`*apsCnt` receives a new APS counter even when the request is then refused. The exception is a refusal with code 1, where it may be left unwritten and callers must not use it. ZCL and ZDO use it to match responses, so it must be valid before the function returns.

### 2.2 Return value

| Value | Meaning |
|---|---|
| 0 | accepted; one confirm per destination follows |
| 1 | fragmentation permitted together with binding addressing, or the configured fragment size is 0 |
| 4 | a fragmented transmission is already in progress |
| 6 | payload too long for an unfragmented frame |
| 10 | no memory for a fragmented transmission |
| 11 | fragmentation needed, but the destination is a group or a short broadcast |
| 0x39 | no stack buffer |

No confirm follows a non-zero value.

### 2.3 Fragmentation choice (2.2.8.4.5)

With `APS_TX_OPT_FRAG_PERMITTED`:

- a payload not longer than `aps_fragment_payload_size` is sent as an ordinary frame, without extended header;
- a longer payload is sent fragmented, always with APS acknowledgement, whether or not `APS_TX_OPT_ACK_TX` was given.

Without the option the payload must fit a single frame. A length above 255, or above what a stack buffer can hold, is refused with 6. This is a requirement; nothing is sent. Observation: existing stacks reduce such a length to 8 bits and send a truncated payload.

Unfragmented payloads that fit a buffer but not one MAC frame are not detected here; the lower layers report them in the confirm.

## 3. Confirm: `af_dataCnfHandler(arg)`

`arg` is an event buffer with an `apsdeDataConf_t`. Runs in stack task context.

- `srcEndpoint` 0: the ZDO endpoint's `cb_cnf` is called.
- Other: `cb_cnf` of the registered endpoint with that number is called.
- No such endpoint, or no callback: nothing is called.

The handler frees the event buffer after the callback returns. A callback must neither free nor keep it. Contents and possible statuses: aps.md section 5. Handles of the stack itself never arrive here.

## 4. Indication: `af_aps_data_entry(arg)`

`arg` is a `zb_buf_t` starting with an `aps_data_ind_t`, `asdu` pointing into the same buffer. Ownership passes to AF. Runs in stack task context.

### 4.1 ZDO endpoint

`dst_ep` 0 with profile 0x0000: the `zb_buf_t` itself is given to the ZDO endpoint's `cb_rx`, which owns and frees it. Another profile on endpoint 0, or no `cb_rx`: AF frees it.

### 4.2 Application endpoints

The receiver gets a copy in an event buffer; the `zb_buf_t` is freed. Layout of the copy:

| Position | Content |
|---|---|
| start | `aps_data_ind_t`; `asdu` points to the copied ASDU in the same event buffer |
| next | 16-bit ASDU length |
| next | ASDU |

`cb_rx` owns the event buffer and must release it with `ev_buf_free`. The ZCL receive handler does so. The size calculation must be at least 16 bits wide.

### 4.3 Matching

| `dst_ep` | Receivers |
|---|---|
| 1..254 | the registered endpoint with that number, if the profile matches |
| 0xFF | every registered application endpoint whose profile matches; a separate copy each, with `dst_ep` set to that endpoint |

The profile matches if it equals the endpoint's, or is the wildcard 0xFFFF, or is `LL_PROFILE_ID` (0xC05E). With the wildcard, the indication shows the endpoint's own profile instead of 0xFFFF.

Clusters are not checked; an unsupported cluster is for ZCL to answer.

If there is no match, no `cb_rx`, or no memory, the data is dropped without a trace on air. If memory runs out during delivery to 0xFF, the remaining endpoints are skipped.

Group frames arrive here already addressed to one member endpoint each (aps.md 7.5).

## 5. Reassembled data: `af_aps_data_fragment_entry(arg)`

`arg` is an event buffer with the layout of 4.2. AF owns it and does not copy it.

- Only a unicast destination endpoint 1..254 is served, by the matching rules of 4.3. `cb_rx` then owns the buffer.
- Otherwise the buffer is freed. This includes endpoint 0: delivery of fragmented ZDP messages is out of scope.

An application cannot distinguish reassembled data from an ordinary indication, except by length.

## 6. Ownership summary

| Object | Freed by |
|---|---|
| payload passed to `af_dataSend` | caller |
| confirm | AF, after `cb_cnf` |
| indication to ZDO (`zb_buf_t`) | ZDO `cb_rx` |
| indication to an application endpoint (event buffer) | that endpoint's `cb_rx` |
| undeliverable indication | AF |

## 7. Exchanges with neighbours

| Peer | To AF | From AF |
|---|---|---|
| APS | indications, reassembled data, confirms | data requests, whole or to be fragmented; a new APS counter |
| Applications, ZCL, Green Power | `af_dataSend` | `cb_rx`, `cb_cnf` |
| ZDO | `af_dataSend` with endpoint 0 | `cb_rx`, `cb_cnf` of the ZDO endpoint |
