# Green Power stubs, base and security

Sources by kind: SDK headers (cGP_stub.h, dGP_stub.h, gp_base.h, gp_sec.h); open SDK callers (GP proxy, sink and combined basic device); observed behaviour. The Green Power specification was not available as a file; formats are given in full. Rules marked **Unverified** rest on observation or a project decision and are collected in section 10.

Proxy, sink, translation table and GP cluster are open SDK code. The library supplies the stubs between MAC and that code. GPD = Green Power device, GPDF = its frame, GPEP = the Green Power endpoint code above the stubs. All fields are little-endian.

## 1. Exported symbols (roles R C only)

Signatures: cGP_stub.h (cGp_dataReq, cGp_dataCnf, cGp_mcpsDataInd), gp_sec.h (gpCcmStar, gpdKeyWithTCLK), gp_base.h (g_gpBaseCtx and the functions of sections 6 and 7), dGP_stub.h (the others).

| Symbol | nm |
|---|---|
| cGp_dataReq, cGp_dataCnf, cGp_mcpsDataInd | T |
| dGp_dataInd, cGpDataCnfHandler, gpDataReq, gpSecRsp, gpStubCbInit, dGpStubHandleGet, gpNwkHdrFrameCtrlBuild | T |
| gpTxQueueFree, gpTxQueueMaintenceClear, gpDataIndEntryFreeGet, gpDataIndSecReqEntryClear, gpDataIndGet | T |
| gpSwitchToTransmitChannel, gpTransmitChannelTimeoutStop, gpAliasSrcAddrDerived, gppTunnelingDelayGet, gpTranimitGPDF, gpDevAnnceAliasSend | T |
| gpDataIndDuplicateFind, gpDataTunneledDuplicateCheck, gpSecKeyTypeMappingChk, gpKeyRecovery | T |
| gpCcmStar, gpdKeyWithTCLK | T |
| g_gpBaseCtx | D |
| g_gpDataIndSecReqTab, gpTxQueue | C |

gpTxQueue is one gp_data_req_pending_t (dGP_stub.h), zero-initialised, holding the one queued frame: the GP-DATA.request buffer, its handle, and a used flag that is 0 while the queue is empty. No SDK header declares the variable, so the library declares it itself. The ED library has no GP symbols.

## 2. GPDF format

| Field | Size | Present |
|---|---|---|
| NWK frame control | 1 | always |
| Extended NWK frame control | 1 | extension bit set |
| SrcID | 4 | data frame with application id 0; maintenance frame only with extension and application id 0 |
| Endpoint | 1 | application id 2 |
| Security frame counter | 4 | security level 2 or 3 |
| Command id and payload | 1 + n | always; encrypted at level 3 |
| MIC | 4 | security level 2 or 3 |

NWK frame control: bits 0-1 frame type (0 data, 1 maintenance), bits 2-5 protocol version (3), bit 6 auto-commissioning, bit 7 extension.

Extended frame control: bits 0-2 application id, bits 3-4 security level, bit 5 security key (0 shared, 1 individual), bit 6 rxAfterTx, bit 7 direction (0 from GPD, 1 to GPD). Without it: application id 0, level 0, key 0, rxAfterTx 0, direction 0.

Application id 0 identifies the GPD by SrcID, 2 by its IEEE address, carried as MAC source address, plus endpoint. Others are unsupported.

| Security level | Meaning |
|---|---|
| 0 | none; the MAC sequence number serves as frame counter |
| 1 | reserved, rejected |
| 2 | 4-octet counter, 4-octet MIC, clear payload |
| 3 | 4-octet counter, 4-octet MIC, encrypted payload |

Key types: 0 none, 1 network key, 2 GPD group key, 3 group key derived from the network key, 4 out-of-the-box key, 7 derived individual key. Types 1-3 are shared, 4 and 7 individual.

gpNwkHdrFrameCtrlBuild returns the frame control octet for its arguments and fills the extended octet. The extension bit is set exactly when the caller passes a pointer for the extended octet (not NULL); the octet is then filled, even if all fields are default. Protocol version is 3.

## 3. Common stub (MAC side)

**cGp_mcpsDataInd(buffer)**: receives a MAC data indication whose payload may be a GPDF. Accepted when the version is 3 and the type data or maintenance, and additionally: a maintenance frame has no extension; with extension, application id is 0 or 2, direction is 0, and auto-commissioning is not combined with rxAfterTx. Others are freed. An accepted frame goes to dGp_dataInd as dgp_data_ind_t: addresses, PAN ids, RSSI, LQI, MAC sequence number, frame pointer and length.

**cGp_dataReq(buffer)**: transmits a cgp_data_req_t through the MAC with the given addressing; MAC acknowledgement as in its options. The CSMA option has no effect, because the MAC always uses CSMA (mac.md). It can run as a timer callback and returns -1 (one-shot).

**cGp_dataCnf(buffer)**: receives the MAC confirm and hands status and handle to cGpDataCnfHandler.

**cGpDataCnfHandler(buffer)**: reports GP-DATA.confirm with GPDF_SENDING_FINALIZED and the frame's handle, then frees the buffer. For handle GP_HANDLE_CHANNEL_CONFIGURATION it first ends the transmit-channel period (section 7).

## 4. Dedicated stub: receive

gpStubCbInit(callbacks) empties the transmit queue and the indication table and stores the pointer to gp_stubCb_t: gpDataCnfCb, gpDataIndCb, gpSecReqCb. NULL members are skipped. Callbacks run in stack task context.

**dGp_dataInd(buffer)** takes the buffer. Dropped frames:

- header or payload shorter than the format requires;
- application id 2 without extended MAC source address;
- security level 1;
- command id 0xF0 or above in a level 0 or 2 frame, or in a maintenance frame;
- a duplicate: another table entry, waiting or retained, has the same application id, GPD id and frame counter;
- table full or no buffer.

A maintenance frame without auto-commissioning asks for a reply: a queued maintenance frame (SrcID 0) is sent to it.

Accepted frames occupy an entry of g_gpDataIndSecReqTab (4 entries, gp_data_ind_entry_t) under a new handle, and gpSecReqCb receives a buffer with gp_sec_req_t (GPD id, endpoint, level, key bit, counter, handle). The GPEP must answer with gpSecRsp using the same handle. Without gpSecReqCb the request is freed.

**gpSecRsp(buffer)** (gp_sec_rsp_t) takes the buffer. Unknown handle: freed.

| Status | Behaviour |
|---|---|
| DROP_FRAME | frame discarded |
| MATCH | security processed with the supplied key and key type; indication NO_SECURITY for level 0, SEC_SUCCESS otherwise |
| TX_THEN_DROP | security processed; queued frame sent if rxAfterTx; frame discarded without indication |
| PASS_UNPROCESSED | indication UNPROCESSED; payload as received, still encrypted at level 3; the MIC is in its own field and not counted in the payload length; the queued frame is sent if rxAfterTx |
| ERROR | entry and held frame are released at once; no indication, nothing transmitted. **Unverified** |

Security failure for MATCH or TX_THEN_DROP: indication AUTH_FAILURE, nothing is transmitted. A decrypted command id of 0xF0 or above: discarded. After an indication with rxAfterTx set, the queued frame for that GPD is sent.

**Indication**: gpDataIndCb receives gp_data_ind_t. The library keeps the buffer; the callback must not free it or use it later. No indication is given while the radio is on a temporary transmit channel different from the operational one.

Entry life: after an indication an entry stays for `gpDuplicateTimeout` seconds (2 by default) to detect duplicates, then it and its buffer are released. The one-second clock (common.md 5) counts the time, so release may come up to one second late. Without gpDataIndCb the entry is released at once. Entries waiting for GP-SEC.response do not age.

Table helpers: gpDataIndEntryFreeGet returns a free entry or NULL; gpDataIndGet(handle) the entry with that handle or NULL; gpDataIndSecReqEntryClear frees the entry's buffer and marks it unused. dGpStubHandleGet returns the next handle in 0x70..0xBD, wrapping.

## 5. Dedicated stub: transmit queue

One frame can be queued (`GP_TX_QUEUE_MAX_NUM`).

**gpDataReq(buffer)** (gp_data_req_t) takes the buffer. Requests without useGpTxQueue, or with an application id other than 0 and 2, are freed without confirm. Queued frames do not expire: the requested lifetime is ignored and ENTRY_EXPIRED is never reported. **Unverified**.

An entry matches when application id and GPD id are equal, and, for application id 2 with txOnMatchingEndpoint set in the new request, also the endpoint.

| Queue | action TRUE (add) | action FALSE (remove) |
|---|---|---|
| matching entry | replaced; ENTRY_REPLACED with the old handle | removed; ENTRY_REMOVED |
| free | stored; ENTRY_ADDED | ENTRY_REMOVED |
| occupied by another GPD | TX_QUEUE_FULL | ENTRY_REMOVED |

Confirms go to gpDataCnfCb with status and handle: the handle of the queued entry when it matches, otherwise that of the request.

**Transmission**: when a frame with rxAfterTx arrives from the matching GPD (for application id 2 the endpoint must be equal, or the received endpoint 0xFF; **Unverified**), the queued frame is sent `GP_TX_OFFSET` (20 ms) after reception, without acknowledgement, and the queue becomes empty. Completion: GPDF_SENDING_FINALIZED.

No security is applied: no counter, no MIC. Destination PAN 0xFFFF, no source address, destination 0xFFFF for application id 0 or the GPD's IEEE address for 2. Frame content:

| Reply to | Octets |
|---|---|
| data frame | frame control 0x8C; extended frame control with the application id and direction 1, other fields 0; SrcID (4) or endpoint (1); command id; payload |
| maintenance frame | frame control 0x0D; command id; payload |

gpTxQueueFree empties the queue without confirm. gpTxQueueMaintenceClear does so only if the entry is for SrcID 0 with application id 0.

**gpTranimitGPDF(request)**: convenience for the GPEP. Assigns the handle (0xBE for Channel Configuration, command 0xF3, otherwise a new one) and writes it to the caller's structure, copies request and payload, and queues it from a task. Without a buffer nothing happens. The caller keeps its structure.

## 6. Duplicate detection

gpDataIndDuplicateFind(appId, gpdId, counter, handle): TRUE if an entry with a different handle has the same application id, GPD id and counter.

gpDataTunneledDuplicateCheck(appId, gpdId, counter): for frames received through a proxy. TRUE if the frame is a duplicate or no entry is free. Otherwise it is recorded under handle 0xBF for gpDuplicateTimeout seconds and FALSE is returned. A repeated tunnelled frame must be found as duplicate too, although its earlier entry has the same handle 0xBF. **Unverified**.

## 7. Base functions

g_gpBaseCtx starts with no timer, operational channel 0 and duplicate timeout 2 s. The open cluster code may change the timeout.

**gpSwitchToTransmitChannel(operational, temporary)**: both are channel numbers minus 11. g_gpBaseCtx keeps the operational channel as a real channel number (11..26), and the radio tuned to the temporary one for 5000 ms. On expiry the radio returns and a queued maintenance frame is removed. A new call restarts the period.

**gpTransmitChannelTimeoutStop**: ends the period now and returns to the operational channel. No effect when no period is running.

**gpAliasSrcAddrDerived(appId, gpdId)**: alias NWK address for a GPD. The id is the SrcID, or for application id 2 the low 4 octets of the IEEE address.
1. The low 16 bits, if in 0x0001..0xFFF6.
2. Else the exclusive-or of low and high 16 bits, if in that range.
3. Else 0x0007 if the low 16 bits are 0, otherwise the low 16 bits minus 8.
Other application ids give 0x0007. The upper limit 0xFFF6 is **Unverified**.

**gppTunnelingDelayGet(rxAfterTx, lqi, firstToForward, noRoute)** returns ms: base 32 with rxAfterTx, otherwise 5. Plus 100 without route; with a route and not first to forward, plus 32 if LQI is non-zero or 96 if it is 0.

**gpDevAnnceAliasSend(alias)**: broadcasts a Device_annce with the alias as short address, IEEE all 0xFF, capability 0; NWK source is the alias with sequence number 0. Other devices then resolve an address conflict with the alias.

**gpSecKeyTypeMappingChk(table key type, key bit of the GPDF)**: despite its name returns TRUE when the two do **not** fit, and callers treat TRUE as failure. Key bit 1 does not fit types 0-3; key bit 0 does not fit types 4 and 7; reserved types 5 and 6 never fit.

**gpKeyRecovery** (inputs: key bit of the GPDF, key type and key of the table entry, status; outputs: key type, key): selects the key for a GP-SEC.response. Returns `status` and fills both outputs, or returns DROP_FRAME when no key exists.

| Key bit | Entry key type | Key, first non-zero |
|---|---|---|
| 1 | 4 or 7 | entry key |
| 0 | 1 | entry key; shared key attribute if its type is 1; active network key |
| 0 | 2 or 3 | entry key; shared key attribute if its type is the same |
| other combinations | | DROP_FRAME |

The shared key attribute and its type are `zclGpAttr_gpSharedSecKey` and `zclGpAttr_gpSharedSecKeyType` of the open GP cluster.

## 8. Security

Both functions use CCM* with AES-128, 2-octet length field, 4-octet MIC, 13-octet nonce:

| Offset | Size | Content |
|---|---|---|
| 0 | 8 | source address: SrcID twice for application id 0, IEEE address for 2 |
| 8 | 4 | frame counter |
| 12 | 1 | security control, 0x05 |

**gpCcmStar(...)**: verifies and decrypts a received GPDF. The header (section 2 up to and including the frame counter) is rebuilt from the arguments as that of a data frame with extension and direction 0; gpdAsdu covers command id and payload.

| Level | Authenticated only | Encrypted |
|---|---|---|
| 0 | returns SUCCESS without processing | |
| 2 | header and payload | none |
| 3 | header | payload, decrypted in place |

Returns SUCCESS or FAILURE. FAILURE: wrong MIC, level 1, unsupported application id, no memory. After a failure the payload is as received.

**gpdKeyWithTCLK(appId, gpdId, dataLen, data, counter, mic, key, encrypt)**: protects a GPD key (16 octets) in commissioning frames with the Trust Center link key. Data is transformed in place. Authenticated data: SrcID, or the low 4 octets of the IEEE address (4 octets).

- Decrypt (key from a GPD): nonce as above with those same 4 octets as frame counter. MIC is verified; FAILURE if wrong.
- Encrypt (key to a GPD): frame counter from the argument; MIC is output. Application id 0: nonce octets 0-3 are zero and 4-7 the SrcID. Application id 2: security control is 0xC5. Both forms are **Unverified**.

## 9. Timers

| Timer | Value |
|---|---|
| reply after a received frame | 20 ms |
| temporary transmit channel | 5000 ms |
| duplicate retention | gpDuplicateTimeout s, 2 by default |

## 10. Unverified against the Green Power specification

Implement as written; check when the specification is available.

- Alias address upper limit 0xFFF6 (7).
- Nonce of keys sent to a GPD (8).
- Lifetime of a queued frame ignored (5).
- Repeated tunnelled frames are duplicates (6).
- GP-SEC.response status ERROR releases the held frame at once, without indication (4).
- Endpoint match with a received endpoint 0xFF (5).
