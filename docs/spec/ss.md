# SS: security service

## 0. Sources

- SDK headers: `security_service.h`, `aps_api.h`, `nwk.h`, `zb_api.h`, `zdo_api.h`, `bdb.h`, `zb_common.h`, `drv_nv.h`.
- Open SDK sources: security information NV access, BDB commissioning, touchlink, power management, crypto self test, applications (as callers).
- Standard: Zigbee specification 05-3474-22 ("R22"), clause 4, clause 2.2.8.4.1, Annexes A, B, C. Section numbers below refer to it.
- Observed behaviour of existing stacks, stated as observations.
- Project decisions, stated as requirements.

Roles: ED, R (router), C (coordinator, which is the Trust Center, TC). Multi-byte fields are little-endian. "Pair" means an `ss_dev_pair_set_t`; "unique" and "global" are the key types of `ss_linkKeytype_e`.

## 1. Symbols

| Symbol | Kind | Roles | Section |
|---|---|---|---|
| `ss_ib` | data, statically initialised | ED R C | 2 |
| `g_ssDevKeyPair` | data, zero-initialised | ED R | 2.4 |
| `g_ssTcKeyPair` | data, zero-initialised, `SS_TC_KEY_PAIR_CACHE_NUM` elements | C | 2.4 |
| `ss_zdoInit` | function | ED R C | 3.1 |
| `ss_securityModeSet`, `ss_securityModeIsDistributed` | function | ED R C | 3.2 |
| `ss_pubLinkKeySelect` | function | ED R C | 3.3 |
| `ss_nwkKeyGenerate`, `ss_nwkKeyStore`, `ss_keyPreconfigured` | function | ED R C | 4.1 |
| `ss_devKeyPairSave`, `ss_devKeyPairFind`, `ss_devKeyPairDelete`, `ss_devKeyPairInfoGet`, `ss_nodeMacAddrFromdevKeyPair` | function | ED R C | 4.2 |
| `ss_outgoingFrameCntGet`, `zdo_ssInfoUpdate` | function | ED R C | 4.3 |
| `aes_ccmAuthTran`, `aes_ccmEncTran`, `aes_ccmDecTran`, `aes_ccmDecAuthTran`, `ss_mmoHash` | function | ED R C | 5 |

Provided by open SDK sources, not to be defined here: `zdo_ssInfoSaveToFlash`, `zdo_ssInfoInit`, `zdo_ssInfoKeyGet`, and the key constants `tcLinkKeyCentralDefault`, `linkKeyDistributedCertification`, `touchLinkKeyCertification`.

Library symbols of other modules that expose this one to the application: `zb_apsmeTransportKeyReq`, `zb_apsmeRemoveDevReq`, `zb_apsmeRequestKeyReq`, `zb_apsmeSwitchKeyReq`, `zb_tcUpdateNwkKey`, `zb_preConfigNwkKey`, the constants `g_null_securityKey`, `linkKeyDistributedMaster`, `touchLinkKeyMaster`, and the ZDO accessors for "use TC security on network key rotation". Their security effects are described below. Values of the two master keys: 1.1.

Signatures: `security_service.h` for `ss_*`, `aes_ccm*`, `zdo_ssInfoUpdate` and the three data symbols; `zb_api.h` for `zb_*`; `zb_common.h` for the key constants. `u8` results of the pair functions are `nv_sts_t` values.

### 1.1 Master keys supplied by the build

The values of `linkKeyDistributedMaster` and `touchLinkKeyMaster` are not published by the sources this project may use, so they are not in the repository. Requirements:

- The library defines both symbols. The build supplies the values through a git-ignored header or a build option. A value must not be taken from a vendor archive.
- Not supplied: `linkKeyDistributedMaster` has the content of the certification key that the open SDK defines (`linkKeyDistributedCertification`), `touchLinkKeyMaster` is all zero, and the build prints a warning.
- Each symbol is an object with its own address even when contents are equal. The open BDB source tells `linkKeyDistributedMaster` and `linkKeyDistributedCertification` apart by address.
- Consequence of the fallback: joining distributed networks and touchlink do not work with production devices, and the distributed key gives no secrecy, since it is public. Networks with a Trust Center are not affected.

## 2. Global data

### 2.1 `ss_ib` (`ss_info_base_t`)

| Field | Meaning | Written by |
|---|---|---|
| `ssTimeoutPeriod` | apsSecurityTimeOutPeriod (Table 4-28), 5000 ms | `ss_zdoInit` |
| `outgoingFrameCounter` | the only outgoing counter, for NWK and all APS keys | this module, BDB |
| `prevOutgoingFrameCounter` | counter value at the last NV save | this module, BDB |
| `keyPairSetNew` | address of `g_ssDevKeyPair` or `g_ssTcKeyPair` | static value, `zdo_ssInfoInit` |
| `nwkSecurMaterialSet[]` | network keys: key, sequence number, type | this module |
| `devKeyPairNum` | number of stored pairs | this module |
| `trust_center_address` | zero: unknown; all 0xFF: distributed network | this module, BDB, API |
| `securityLevel` | 5 or 0 | `ss_zdoInit` |
| `secureAllFresh` | nwkAllFresh | `ss_zdoInit` |
| `activeSecureMaterialIndex`, `activeKeySeqNum` | active network key | this module |
| `reserved` | global link key choice, `ss_glbLKId_e`, by `SSIB_GLK_FLAG_SET` | BDB, this module |
| `preConfiguredKeyType` | bit set of `ss_preconfiguredKey_e` | BDB, API |
| `tcPolicy` | section 9 | this module, BDB, application |
| `tcLinkKey`, `tcLinkKeyType` | global or preconfigured TC link key and its type | BDB, this module |
| `distributeLinkKey` | link key of distributed networks | BDB, this module |
| `touchLinkKey` | touchlink key | touchlink |

Static initial values: `tcLinkKey` = `tcLinkKeyCentralDefault`, `distributeLinkKey` = `linkKeyDistributedMaster`, `keyPairSetNew` as above, `touchLinkKey` the address of any readable 16-octet key; touchlink sets the field before use. All else zero.

The structure is larger on C, since `tcPolicy` has four more members there.

### 2.2 Persistence of `ss_ib`

Item `NV_ITEM_APS_SSIB` of `NV_MODULE_APS`, the whole structure as an image, through the open functions `zdo_ssInfoSaveToFlash` and `zdo_ssInfoInit`. The size and hence the validity depend on the role. The four addresses in the image are meaningless after a firmware change: `keyPairSetNew` is repaired by `zdo_ssInfoInit`; `tcLinkKey` and `distributeLinkKey` by BDB, according to `reserved`; `touchLinkKey` by touchlink. This module must not dereference them earlier.

It is saved when the network key, active key, mode or TC address has changed as part of joining, commissioning or key switching.

### 2.3 Pair, `ss_dev_pair_set_t`, packed, 36 octets (Table 4-29)

| Offset | Size | Field |
|---|---|---|
| 0 | 8 | device IEEE address |
| 8 | 16 | link key |
| 24 | 1 | attribute: 0 provisional, 1 unverified, 2 verified |
| 25 | 1 | type: 0 unique, 1 global |
| 26 | 1 | in use; not significant in a stored record |
| 27 | 1 | reserved |
| 28 | 4 | outgoing frame counter, not used (section 6.3) |
| 32 | 4 | incoming frame counter: lowest acceptable value at the time of saving (section 4.2) |

**Observation** (compatibility): existing builds store pairs added before the device joins, for example from an install code, with octet 26 equal to 0. A stored pair is present when its NV item is valid; removal invalidates the item. Reading, searching and counting shall not depend on octet 26.

### 2.4 Keys under negotiation (RAM only)

- `g_ssDevKeyPair` (ED, R): the new TC link key received but not yet confirmed, and its timer.
- `g_ssTcKeyPair` (C): up to 10 keys issued and not yet verified, each with its remaining lifetime in seconds.

Both expire after `ssTimeoutPeriod`. An expired key is forgotten; the previous key stays valid.

## 3. Initialisation and mode

### 3.1 `ss_zdoInit(enSecurity)`

Called once during ZDO initialisation, after NV and the neighbour and address tables are available.

| Condition | Result |
|---|---|
| device on a network and security information restored from NV | `aps_authenticated` set; neighbours' incoming counters 0; pairs recounted; a valid TC address mapped to short address 0x0000 |
| otherwise, `enSecurity` TRUE | level 5, `secureAllFresh` 1, no preconfigured key, no pairs |
| otherwise, `enSecurity` FALSE | level 0 |

In all cases `ssTimeoutPeriod` = 5000 ms and `outgoingFrameCounter` is taken from NV, or 0 if none is stored. On C: `allowJoins` = TRUE; `allowRejoins` = TRUE only if the own stack revision is 20 or lower. A soft reset must not leave negotiated keys or timers of the previous run.

### 3.2 Security mode

`ss_securityModeSet(m)`: distributed sets the TC address to all 0xFF (4.8.1) and `updateTCLKrequired` to FALSE. Centralised sets it to zero, i.e. unknown (4.9.2), and `updateTCLKrequired` to TRUE. Calling it while authenticated with a known TC is a caller error, reported as a system exception event.

`ss_securityModeIsDistributed()`: TRUE if and only if the TC address is all 0xFF.

### 3.3 `ss_pubLinkKeySelect(ks)`

Selects which public keys a joining device may try when its configured link key does not open the first Transport-Key (`ss_pubLinkKeyOpt_e`, a bit set). Default: `LINKKEY_MASTER_KEY_EN`. `LINKKEY_PUBLINK_KEY_DIS` permits none.

| Bit | Centralised candidate | Distributed candidate |
|---|---|---|
| `LINKKEY_MASTER_KEY_EN` | `tcLinkKeyCentralDefault` | `linkKeyDistributedMaster` |
| `LINKKEY_CERTIFICATION_KEY_EN` | - | `linkKeyDistributedCertification` |

Only a factory-new, unauthenticated device tries them, and only for a Transport-Key. The candidate that verifies becomes `tcLinkKey` or `distributeLinkKey`, and `reserved` records which.

## 4. Key material

### 4.1 Network keys

Two slots, an active and an alternate key (4.6.3.4.2, 4.3.4.1).

- `ss_nwkKeyStore(key)`: stores the 16-octet key as the active key with sequence number 0.
- `ss_nwkKeyGenerate(key)`: the same with 16 random octets, also returned in `key`. The random source must satisfy 4.5.4.1.
- `ss_keyPreconfigured()`: TRUE if the active key is non-zero. NWK uses it to decide whether its commands can be secured.
- `zb_preConfigNwkKey(key, enTransKey)`: factory-new device only. Stores the key as `ss_nwkKeyStore` and sets `SS_PRECONFIGURED_NWKKEY`. With `enTransKey` FALSE the device counts as authenticated at once; with TRUE it still waits for a Transport-Key, whose key is zero (4.6.3.2).

An all-zero key means "no key" and must never secure a frame.

### 4.2 Link key pairs

Stored in `NV_MODULE_KEYPAIR`, item `NV_ITEM_SS_KEY_PAIR`, one record of 36 octets per pair, several records under the same item identifier. NV is the reference for everything except the current incoming counter.

| Function | Contract |
|---|---|
| `ss_devKeyPairSave(pair)` | adds a record and increments `devKeyPairNum`. It does not replace an older record of the same address; the caller deletes that first |
| `ss_devKeyPairFind(addr, out)` | `NV_SUCC` and a copy with the current incoming counter, or `NV_ITEM_NOT_FOUND`. Order of preference: verified unique pair of the address; unverified pair of the address; a stored global key, whatever its address. A provisional unique pair is not returned |
| `ss_devKeyPairDelete(addr)` | removes one record of that address and decrements the count; returns the NV status |
| `ss_devKeyPairInfoGet()` | counts the valid records, updates `devKeyPairNum`, returns the count |
| `ss_nodeMacAddrFromdevKeyPair(start, num, validNum, list)` | skips `start` valid records and copies up to `num` addresses to `list`; `*validNum` is the number copied; returns the total number of valid records. If NV cannot be read: returns 0, `*validNum` = 0 |

**Incoming counters of unique pairs.** On C, requirements:

- The current value lives in RAM, one per pair. It starts from the value in the record and advances with each accepted frame (4.4.1.2 step 8). `ss_devKeyPairFind` and every freshness check use the RAM value.
- It is written to NV only together with another change of the same record, never for its own sake (flash wear).
- Capacity: the SDK headers have no constant of its own for the pair table. The number of pairs is bounded by the address map, `TL_ZB_NWK_ADDR_MAP_NUM` at compile time and `TL_ZB_NWK_ADDR_MAP_SIZE` at run time; the smaller one applies. RAM is reserved for that many counters. A pair beyond the bound is not saved, so that no pair exists whose counter cannot be tracked. A tracked counter must not be displaced to make room.
- Deleting a pair forgets its counter. A pair saved with a new key starts with the counter given in it.

**Deviation**: R and ED keep no counter in RAM. `ss_devKeyPairFind` and every freshness check use the value of the NV record, which an accepted frame does not advance, so 4.4.1.2 step 8 is not met: a captured frame with a counter not below the stored one is accepted again, any number of times. The value of the record is that of the Confirm-Key that verified the key. Keys under negotiation keep their counter in RAM as before. The bound on the number of pairs stays. Application level replays (ZCL commands) are not detected by APS on these roles.

Known limitation: after a restart the expected counter is the saved one, normally still the value of the moment when the key was verified. Until the first genuine frame of that device has been accepted, any earlier frame captured under the same key is accepted as well; from then on only frames newer than the last accepted one are.

### 4.3 Outgoing frame counter (4.3.4)

- Kept across factory reset, leave and joining another network. It never goes back, not even on a network key switch. **Deviation** from the standard, which resets it above 0x80000000: this counter also forms the nonces of link keys, which a switch does not change, and a CCM* nonce must never recur under one key. Peers accept this, since they expect 0 or more after a switch. **Observation**: existing builds reset it.
- `ss_outgoingFrameCntGet()` returns the current value. Power management keeps it across deep sleep with retention.
- NV: stored by `nv_nwkFrameCountSaveToFlash`, restored by `nv_nwkFrameCountFromFlash`.
- `zdo_ssInfoUpdate()` is called from the main task loop. When the device is on a network and BDB is idle, it saves the counter once it has advanced by `SS_UPDATE_FRAMECOUNT_THRES` (1024) since the last save. It must not write again while the counter stands still.
- After a power loss BDB adds 1024 to the restored value and saves it. The counter used on air must therefore never be 1024 or more above the stored value. This bound has priority over the "BDB idle" condition: a counter about to exceed it is saved first.
- It is also saved at commissioning and on a key switch.
- 0xFFFFFFFF is never sent. When the counter has reached it, securing fails for NWK and APS frames and the counter does not wrap (4.3.1.1, 4.4.1.1). Observation: existing stacks do not check.

## 5. Cryptographic functions

### 5.1 CCM* (Annex A)

L = 2; the nonce `iv` is 13 octets; `M` / `micLen` is the MIC length, 4 in this stack. `mStr` is processed in place. `aStr` is not changed.

| Function | Effect |
|---|---|
| `aes_ccmAuthTran` | authentication transformation (A.2.2) over `aStr` and plain `mStr`; the unencrypted tag T goes to `result`. Returns 0, or 0xFF if resources are lacking |
| `aes_ccmEncTran` | encryption transformation (A.2.3): encrypts `mStr`; `result` holds T on entry and the encrypted tag U on return. Returns 0 |
| `aes_ccmDecTran` | decryption transformation (A.3.1): decrypts `mStr`; `mic` holds U on entry and T on return. Returns 0 |
| `aes_ccmDecAuthTran` | authentication check (A.3.2) over `aStr` and decrypted `mStr` against T in `mic`. Returns 0 if valid, 0xFF if not |

Sender: authentication, then encryption. Receiver: decryption, then checking. `mStrLen` may be 0. The functions must be reentrant with respect to Green Power, which uses them with other nonces and MIC lengths.

Vectors: C.3 (encryption) and C.4 (decryption).

### 5.2 Hashes

- `ss_mmoHash(data, len, result)`: Matyas-Meyer-Oseas hash with AES-128 (B.1.3, B.6); `len` in octets, 0..255; 16-octet `result`, which must not overlap `data`. Vectors: C.5.
- Keyed hash: HMAC with that hash, block size 16 (B.1.4). Vectors: C.6. Needed internally, not exported.

### 5.3 Derived keys (4.5.3)

| Key | Derivation from the link key | Use |
|---|---|---|
| data key | the link key itself | APS data; commands other than Transport-Key |
| key-transport key | HMAC of the octet 0x00 | Transport-Key carrying a network key |
| key-load key | HMAC of the octet 0x02 | Transport-Key carrying a link key |
| verify-key hash | HMAC of the octet 0x03 | Verify-Key |

### 5.4 Install codes

The open BDB source converts an install code to a link key: the code of 16 octets followed by its CRC-16 (polynomial 0x1021 reflected, initial value 0xFFFF, complemented, low octet first) is hashed with `ss_mmoHash`. Vector: code 83FED3407A939723A5C639B26916D505, CRC octets C3 B5, key 66B6900981E1EE3CA4206B6B861C02BB. The TC then holds a unique, unverified pair for the device; the joining device has `tcLinkKeyType` unique.

## 6. Frame security

### 6.1 Auxiliary header (4.5.1)

| Field | Size | Present |
|---|---|---|
| security control: bits 0-2 level, 3-4 key identifier, 5 extended nonce | 1 | always |
| frame counter | 4 | always |
| source IEEE address | 8 | extended nonce bit set |
| key sequence number | 1 | key identifier 1 |

The level is transmitted as 0 and replaced by 5 before cryptographic use on both sides. MIC: 4 octets.

| Use | Key identifier | Extended nonce | Size |
|---|---|---|---|
| NWK | 1 | yes | 14 |
| APS data | 0 | only with `APS_TX_OPT_INCLUDE_NONCE` | 5 or 13 |
| APS command | 0; 2 for a network key; 3 for a link key | yes | 13 |

Nonce (4.5.2.2): source IEEE address (8), frame counter (4), security control with level 5 (1). Authenticated data: all headers up to and including the auxiliary header, with level 5. Encrypted: the payload.

### 6.2 NWK frames (4.3.1)

NWK gives the frame, header length and room for auxiliary header and MIC. It receives the secured frame or a failure. Failure if there is no usable key, no room, or the counter is exhausted (4.3). An outgoing frame is always secured with the active key. Who frees the buffer after a failure is stated in nwk.md; it must be freed once.

Incoming frames, given with their previous-hop information:

| Condition | Result |
|---|---|
| shorter than auxiliary header and MIC | drop; `nwkDecryptFailures` + 1 |
| counter 0xFFFFFFFF, or frame under the active key with a counter lower than the neighbour's expected one | drop; `nwkFCFailure` + 1; the neighbour's failure count + 1; NWK status "bad frame counter" to ZDO |
| key sequence number matches neither slot | drop; NWK status "bad key sequence number" |
| MIC wrong | drop; `nwkDecryptFailures` + 1; no other state changes |

The counters are in `g_sysDiags`. On success the neighbour's age is reset. If the frame was under the active key, or caused a switch to its key, the expected counter becomes the received value + 1. On R and C an unauthenticated child becomes authenticated: an ED becomes a child and is saved; a router becomes a sibling.

The key is found by the sequence number in the frame, the active key first. An empty slot (all-zero key) never matches.

A frame that verifies under the alternate key causes a switch to it (4.3.1.2 step 7, 4.7.3.10.5) if that key is newer than the active one. A key is newer if (its sequence number - the active one) modulo 256 is in 1..127. Observation: existing stacks compare plainly, which fails when the number wraps.

A frame under the previous key is accepted (4.7.3.10.6). It is neither compared with the expected counter nor changes it, since that counter belongs to the active key. Otherwise a neighbour that has reset its counter would be locked out.

Known limitations of freshness: frames under the previous key are not checked; a previous hop without a neighbour entry has no counter and is not checked (4.3.1.2 would need one); after a restart the expected counters are 0.

On C, when the outgoing counter, or a received one, exceeds 0x80000000 and no key update is running, the application callback `ssTcFrameCntReachedCb` is called, so that it can renew the key. For the own outgoing counter, which a switch does not lower, the callback comes once per start of the device; otherwise each renewal would ask for the next.

### 6.3 APS frames: outgoing (4.4.1.1)

Link key for a destination: its stored pair; otherwise `distributeLinkKey` in a distributed network or `tcLinkKey` in a centralised one. If `tcLinkKeyType` on C is unique, a device without a unique pair cannot be addressed, and securing fails. The key attribute does not restrict use, although 4.4.1.1 limits it: a pair from an install code is unverified and must secure the first Transport-Key. The destination's IEEE address must be known in every case, since without it a unique pair could be overlooked; otherwise securing fails. With `securityLevel` 0 no APS security is applied.

All keys share `ss_ib.outgoingFrameCounter`; each secured frame, NWK or APS, takes a new value. Deviation from Table 4-29, which has a counter per key. Receivers only see gaps.

The outgoing counter does not go back at a network key switch (4.3), so no nonce recurs under a link key.

### 6.4 APS frames: incoming (4.4.1.2)

| Condition | Result |
|---|---|
| counter 0xFFFFFFFF, or key identifier 1 | drop |
| too short for its headers and MIC | drop |
| source IEEE address neither in the frame nor in the address map, device authenticated | drop |
| `tcLinkKeyType` unique on C, no unique pair of the source | drop; `apsUnauthorizedKey` + 1 |
| unique pair, counter lower than expected | drop; `apsFCFailure` + 1 |
| MIC wrong | drop; `apsDecryptFailures` + 1 |

Key preference: on ED and R, the key under negotiation with that device; then the stored pair; then, while joining, `distributeLinkKey` if the Transport-Key comes from a parent that is not the coordinator and is itself the securing device; then `tcLinkKey`; then the candidates of section 3.3. On C: the stored pair of the source, then `tcLinkKey` unless its type is unique. The expected counter becomes the received value + 1 only after the MIC has been verified. For global keys no counter is checked.

Some peers repeat a secured frame with its original counter (aps.md 6.3). For a unique key such a repetition is lower than expected and is dropped without acknowledgement, as the standard requires.

## 7. Exchange with ZDO and NWK during joining

Information that passes, not functions:

- **Join indication on R and C**: device IEEE and short address; whether join or rejoin; whether it was secured; capability. Leads to section 8.2 or 8.3.
- **Join result on the joining device**: with success, not authenticated, level not 0, the device waits `TRANSPORT_NETWORK_KEY_WAIT_TIME` (2000 ms) for a network key. Expiry: ZDO reports a failed start. Arrival: ZDO is told that joining is complete.
- **Unauthenticated children** on R and C are removed by NWK after `NWK_UNAUTH_CHILD_TABLE_LIFE_TIME` (5000 ms).
- **BDB** is told the result of a TC link key exchange by `bdb_retrieveTcLinkKeyDone(status)`. BDB drives the exchange: up to 3 attempts, and a Request-Key only if the TC's stack revision is at least 21 (4.9.3).

## 8. APS security commands (4.4.2 to 4.4.10)

General rules:

- Command frame layout: aps.md 11. First payload octet: command identifier. A command shorter than its layout is dropped.
- Commands are sent with the internal handles of `aps_handle_e`. Unless noted, no acknowledgement is requested.
- Requests of the application take a structure from `security_service.h`, which the caller keeps.
- In a centralised network, ED and R act only on commands from the TC (4.4.1.3), except while joining. A command is from the TC if
  - APS-secured: the key that verified it is the one shared with the TC address, and the IEEE address of the source is the TC address or unknown;
  - not APS-secured: the IEEE source field of the command, if it has one, equals the TC address; otherwise the NWK source is 0x0000. NWK security is then required.

| Id | Command | Sender | Receiver | APS security | NWK security |
|---|---|---|---|---|---|
| 0x05 | Transport-Key | C, R | ED, R | see 8.1 | see 8.1 |
| 0x06 | Update-Device | R | C | unique key: required; global: both forms | yes |
| 0x07 | Remove-Device | C | R | required | yes |
| 0x08 | Request-Key | ED, R | C | required | yes |
| 0x09 | Switch-Key | C | ED, R | no | yes |
| 0x0E | Tunnel | C | R | no | yes |
| 0x0F | Verify-Key | ED, R | C | no | yes |
| 0x10 | Confirm-Key | C | ED, R | required on success, otherwise none | yes |

### 8.1 Transport-Key (4.4.2, 4.4.10.1)

| Offset | Size | Network key (type 0x01), 35 octets | TC link key (0x04), 34 | Application link key (0x03), 27 |
|---|---|---|---|---|
| 0 | 1 | identifier | identifier | identifier |
| 1 | 1 | key type | key type | key type |
| 2 | 16 | key | key | key |
| 18 | | sequence number (1) | destination IEEE (8) | partner IEEE (8) |
| next | | destination IEEE (8) | source IEEE (8) | initiator flag (1) |
| next | | source IEEE (8) | - | - |

**Request** (`zb_apsmeTransportKeyReq`; C and R; not supported on ED):

| Case | Sent as |
|---|---|
| destination all zero; network key only | broadcast to 0xFFFF, NWK-secured only |
| `relayByParent` | Tunnel (8.6) to the device in `partnerAddr`; the inner command is APS-secured with the target's link key |
| other | unicast, APS-secured with the target's link key; NWK security as `nwkSecurity` says |

The source field is the own IEEE address, or all 0xFF in a distributed network. A network key sent directly to a joining child uses radius 1 and no route discovery. One sent to an authenticated device for a key update is routed normally.

**Reception of a network key**

- Addressed to the own IEEE address, or to zero.
- Not authenticated: the sender must be the parent, and APS security with a link key is required. The mode becomes distributed if the source field is all 0xFF, or if the parent is not the coordinator and the source field is the parent's own address (observed with existing routers); otherwise centralised, with the source field as TC address, mapped to 0x0000. The key becomes active, unless a network key is preconfigured or the received key is zero; then the existing key stays active. The device is now authenticated.
- Authenticated: the key goes to the alternate slot and becomes active only by Switch-Key or by a frame secured with it. NWK security alone suffices for a broadcast (4.4.1.5). It is accepted only from the TC (4.6.3.4.2), and never in a distributed network (4.8.2). An all-zero key is not stored. A key identical to a stored one changes nothing.
- Counters are not cleared here, since the outgoing counter is shared by both keys (4.3.4).

**Reception of a TC link key**

Accepted only in a centralised network, from the TC, addressed to the own IEEE address and APS-secured. An all-zero key is refused. It becomes the key under negotiation (unverified, unique), `tcLinkKeyType` becomes unique, and a Verify-Key is sent. If no Confirm-Key arrives within `ssTimeoutPeriod`, the key is dropped.

**Application link key.** Out of scope: a received one is ignored.

**Key for another device** (R): sent on, without APS or NWK security, to the child with that IEEE address, handle `APS_CMD_HANDLE_TXKEYCMD_RELAY`. Dropped if it is no child.

**Key rotation with TC security.** If ZDO has "use TC security on network key rotation" set, a broadcast network key without APS security is not adopted. At the following Switch-Key, or on a frame with an unknown key sequence number, the device performs a TC rejoin instead.

### 8.2 Update-Device (4.4.3, 4.4.10.2), 12 octets

Identifier (1), device IEEE address (8), device short address (2), status (1, `ss_apsmeUpdateDevStatus_e`).

**Sent** by a router in a centralised network to 0x0000 when a device joins or rejoins through it (status by Table 4-32), and when a child leaves without rejoining (0x02).

- Unique TC link key: APS-secured.
- Global: one copy without APS security at once, and one APS-secured about 20 ms later (4.4.1.4).
- `aps_updateDevice_holdApsSecurity` set, or no buffer for the second copy: only the first form.

**Received** by C. The sender's IEEE address must be known. APS security is required if `tcLinkKeyType` is unique or the sender has a unique pair.

| Status | Effect |
|---|---|
| 0x00 secured rejoin | none beyond address information |
| 0x01 unsecured join | authorisation (8.3), if `allowJoins` |
| 0x02 left | leave indication to the application; routes, pair, bindings, neighbour and address entries of the device are removed |
| 0x03 TC rejoin | authorisation (8.3); refused in a distributed network |

The two copies described above both arrive. Receiving the second must not change the outcome; sending the same network key twice is harmless.

### 8.3 Authorisation of a joining device (4.6.3.2, 4.7.3)

By role of the device that has been joined to:

| Device | Unsecured join | Secured rejoin | TC rejoin |
|---|---|---|---|
| R, centralised | Update-Device 0x01 | Update-Device 0x00 | Update-Device 0x03 |
| R, distributed | sends the network key itself, secured with `distributeLinkKey` | nothing sent | refused (by NWK) |
| C | decision below | nothing sent; child stored | decision below |

With security level 0 no key is sent; an ED becomes a child, a router a sibling.

TC decision:

- Join: `allowJoins` must be TRUE. Once the join is accepted by policy and callback, and before the network key is sent, an existing verified unique pair of the device is deleted, because the device has evidently been reset. A pair must not be deleted for a join that is refused. Residual risk: a join can be claimed for any IEEE address, so the application should keep joining open only briefly.
- TC rejoin with `allowRejoins` FALSE: refused if the device has no pair, or its key is the well-known default (4.7.3, Table 4-33).
- The application callback `zdoTcJoinIndCb` receives the parent and device IEEE addresses, the short address and the status. If it returns FALSE, the device is refused.
- Refusal is silent; the device times out (4.7.3.4).
- Acceptance: the active network key is sent by Transport-Key, directly without NWK security, or through the parent by Tunnel. If the network key is preconfigured (`SS_PRECONFIGURED_NWKKEY`), an all-zero key is sent.

### 8.4 Remove-Device (4.4.4, 4.4.10.3), 9 octets

Identifier (1), target IEEE address (8). `zb_apsmeRemoveDevReq` sends it to `parentAddr`; if that has no known short address, nothing is sent. A router obeys only the TC and only with APS security. Own address as target: the router leaves the network, without rejoin and without removing its children. A child as target: NWK is asked to make the child leave. Any other target: ignored.

### 8.5 Request-Key (4.4.5, 4.4.10.4), 2 or 10 octets

Identifier (1), type (1: 0x02 application, 0x04 TC link key), partner IEEE address (8, only type 0x02).

`zb_apsmeRequestKeyReq`: short or IEEE destination. Sent only if `tcPolicy.updateTCLKrequired`, so never in a distributed network (4.8.5).

The TC answers type 0x04 if the command was APS-secured, the sender's IEEE address is known and equals the owner of the key and the address in the auxiliary header, if any (4.7.3.6), `allowTCLKrequest` permits, and there is room for another pair (fewer pairs than address map entries - 1; section 4.2). It generates a random key, unverified and unique, holds it in `g_ssTcKeyPair`, and sends it by Transport-Key secured with the **previous** link key. A repeated request before expiry returns the same key and restarts the lifetime. Choice: 4.7.3.6.1 creates a new one, but then two answers crossing each other leave the sides with different keys. If all 10 places are used, the request is ignored. Type 0x02 is ignored: application link keys are out of scope, and 4.7.3.8 allows refusal. All refusals are silent (4.7.3.6).

### 8.6 Tunnel (4.6.3.7, 4.4.10.6)

Identifier (1), destination IEEE address (8), then a complete APS-secured command APDU: APS header (2), auxiliary header (13), encrypted command, MIC (4). The TC sends it to the parent of the target. The receiving router accepts it only for its child, authenticated or not. It sends the inner APDU unchanged to that child, without NWK security, radius 1, handle `APS_CMD_HANDLE_TXKEYCMD_RELAY`, with acknowledgement handling if the inner frame control requests it.

### 8.7 Verify-Key (4.4.7, 4.4.10.7), 26 octets

Identifier (1), key type (1, 0x04), sender's IEEE address (8), hash (16, section 5.3). Sent to the TC as soon as a new TC link key has been received; acknowledgement requested (deviation from 4.4.10, which has none; the same for Confirm-Key).

Reception, first match applies:

| Condition | Result |
|---|---|
| received as broadcast | dropped |
| receiver is not the TC | Confirm-Key 0xA3 `APS_STATUS_ILLEGAL_REQUEST` |
| type is not 0x04, or distributed network | Confirm-Key 0xAA `APS_STATUS_NOT_SUPPORTED` |
| neither a key under negotiation nor a stored unique pair for the sender | Confirm-Key 0xAD `APS_STATUS_SECURITY_FAIL` |
| hash differs | Confirm-Key 0xAD |
| hash fits the key under negotiation | the key becomes verified with incoming counter 0, replaces the stored pair in NV, and Confirm-Key 0x00 is sent |
| hash fits a stored unverified pair | the same, for that pair |
| hash fits a stored verified pair | Confirm-Key 0x00 is sent; the pair and its counter stay as they are, since the command can be replayed |

The key under negotiation is tried first, then the stored pair.

Requirement: errors are answered with Confirm-Key and the error status, as in 4.4.7.2.3. The cases of clause 4.4.8.1.3 are answered too: the answer ends the peer's wait. Observation: existing coordinators do not answer when they hold no key for the sender, and routers ignore the command.

A successful verification ends the negotiation and frees its place. A failed one leaves key and lifetime untouched, since the command is not authenticated and could be forged to abort an exchange.

### 8.8 Confirm-Key (4.4.8, 4.4.10.8), 11 octets

Identifier (1), status (1), key type (1), destination IEEE address (8). Acknowledgement requested. APS-secured with the new key if the status is success, otherwise without APS security.

Accepted by a device that is not the TC, in a centralised network, as unicast, addressed to itself, type 0x04, while a key is under negotiation. A success status is accepted only with APS security. The key that secured it must be the one under negotiation. Success: the key becomes verified, and replaces the stored pair. Its expected counter is the received value + 1, not 0 as in 4.4.8.2.3 item 9, so that this frame cannot be replayed. Other status: the new key is dropped and the old one stays. Both end the timer and are reported to BDB.

### 8.9 Switch-Key (4.4.6, 4.4.10.5), 2 octets

Identifier (1), key sequence number (1). `zb_apsmeSwitchKeyReq`: destination all 0xFF is broadcast to 0xFFFF; another destination is unicast. The broadcast address is a deliberate deviation from 0xFFFD (4.4.6.1.3): it covers sleeping devices too. Requirement: both forms are sent with NWK security only, never with APS security (Table 4-7). On reception an APS-secured one is accepted too (4.4.1.3). Observation: existing stacks APS-secure the unicast form.

The receiver acts only on one from the TC (section 8, general rules), NWK-secured, in a centralised network, and only if the alternate key has that sequence number and is newer (6.2). Anything else is ignored.

**Effect of a switch**, however triggered: the alternate key becomes active; the outgoing counter continues (4.3); the neighbours' expected counters become 0; counter and `ss_ib` are saved.

### 8.10 Network key update by the TC (`zb_tcUpdateNwkKey`, 4.6.3.4.1)

| Event | Action |
|---|---|
| request | the given key is stored as alternate, sequence number = active + 1 modulo 256 |
| 1 s later | Transport-Key to the given destination, zero meaning broadcast |
| its successful confirm, for a broadcast | 3 s wait |
| end of the wait | Switch-Key broadcast |
| its successful confirm | the TC switches |

One update at a time; a request during another one is refused. Not available in distributed networks (4.8.2).

- Unicast distribution: the call is repeated for each router with the **same** key, which keeps the sequence number already given to it. The switch is not automatic then; the application requests it with `zb_apsmeSwitchKeyReq` to the broadcast address, after which the TC switches as well.
- If a confirm reports failure, the update ends, the active key stays, and the update may be requested again.
- Requirement: routers do not hold a broadcast key for sleeping children. Those recover by TC rejoin (4.7.3.10.2). Deviation from the last paragraph of 4.4.2.3.

## 9. Trust Center policy (`ss_tcPolicy_t`, Table 4-33)

| Field | Roles | Value | Enforcement |
|---|---|---|---|
| `useWhiteList` | all | FALSE | not enforced by the library; the application decides in `zdoTcJoinIndCb` |
| `allowInstallCode` | all | 0 | not enforced by the library, left to the application; `tcLinkKeyType` unique has the effect of "required" |
| `updateTCLKrequired` | all | by mode, 3.2 | 8.5 |
| `allowJoins` | C | TRUE | 8.2, 8.3 |
| `allowRejoins` | C | by revision, 3.1 | 8.3 |
| `allowTCLKrequest` | C | 1, set by BDB | 0 never; 1 any device; 2 only devices with a stored pair, as the SDK header states. Table 4-33 and 4.7.3.6 ask for a provisional entry instead; the header prevails. Observation: existing stacks treat 2 as 0 |
| `allowAppLKrequest` | C | 0 | no effect; application link keys are out of scope |

`SS_ALLOW_REMOTE_TC_POLICY_CHANGE` (C, defined by the application build) concerns Mgmt_Permit_Joining_req with TC significance (4.7.3.2) and is evaluated by ZDO.

## 10. Distributed networks and touchlink

- TC address all 0xFF. Every router admits devices by itself. No key updates, Request-Key, Verify-Key, Update-Device or Remove-Device (4.8).
- Link keys serve only the Transport-Key during joining, always global (4.8.3).
- Touchlink transports the network key with the key at `touchLinkKey`; the open touchlink source does this itself. It obtains a new key from `ss_nwkKeyGenerate`, stores a received one with `ss_nwkKeyStore`, and sets `aps_authenticated`; BDB then sets the distributed mode.

## 11. Role differences

| Capability | ED | R | C |
|---|---|---|---|
| receive network key, TC link key; Verify-Key, Confirm-Key as a device | yes | yes | no |
| admit devices | no | yes | yes |
| Update-Device | no | sends | receives |
| relay Tunnel and keys to children | no | yes | no |
| obey Remove-Device | no | yes | no |
| hold keys under negotiation | one | one | ten |
| TC policy and network key update | no | no | yes |

## 12. Exchanges with neighbours

| Peer | To SS | From SS |
|---|---|---|
| NWK | frames to secure or unsecure; join indications; neighbour and address information | results; neighbour authentication state; requests to make a child leave, or to leave itself |
| APS | frames to secure or unsecure; received commands; confirms of internal handles | results; command frames to send |
| ZDO | join result; children that left; own TC rejoin setting | joining complete or failed; device left; security failure indications; request to rejoin |
| BDB, touchlink | link key selection, mode, start of a TC link key exchange | result of the exchange |
| Application | policy, key material, the requests of section 1 | `zdoTcJoinIndCb`, `ssTcFrameCntReachedCb`, leave indication |

All callbacks run in stack task context. Command buffers received belong to this module after hand-over; buffers sent belong to APS.
