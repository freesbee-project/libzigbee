/* SPDX-License-Identifier: Apache-2.0 */
/* Internal to the security service. Files:
 *   ss_ccm.c   CCM*, MMO hash, keyed hash (ss.md 5)
 *   ss_ib.c    ss_ib, mode, network keys, pairs, counters (ss.md 2-4)
 *   ss_frame.c NWK and APS frame security (ss.md 6)
 *   ss_cmd.c   APS commands of a joining or joined device (ss.md 8)
 *   ss_tc.c    admission of devices, TC keys, key update (ss.md 8, 9) */
#ifndef SS_INT_H
#define SS_INT_H

#include "zbi.h"
#include "ss_if.h"
#include "aps_if.h"
#include "nwk_if.h"
#include "zdo_if.h"

#define SS_HASH_INPUT_TRANSPORT 0x00
#define SS_HASH_INPUT_LOAD 0x02
#define SS_HASH_INPUT_VERIFY 0x03

/* HMAC-MMO of the single octet `input` under key (ss.md 5.3). */
void ss_keyedHash(const u8 *key, u8 input, u8 *out);
/* The next outgoing frame counter; FALSE when exhausted. */
bool ss_frameCounterTake(u32 *counter);
/* Expected incoming counter of the unique pair of addr. */
u32 ss_pairCounterGet(const u8 *addr);
void ss_pairCounterSet(const u8 *addr, u32 value);

/* The key of the pair or the global key to use with a partner (ss.md 6.3). */
bool ss_linkKeyFor(const u8 *partner, u8 *key, bool *unique);

/* The key under negotiation with addr, or NULL. */
ss_dev_pair_set_t *ss_pendingKey(const u8 *addr);
#if !ZB_COORDINATOR_ROLE
void ss_pendingKeyDrop(void);
#endif

/* Start a network key switch to the alternate key (ss.md 8.9). */
void ss_nwkKeySwitch(void);
/* A frame verified under the alternate, newer key, or named a key that is in
 * neither slot: act on a pending "TC security on key rotation". */
void ss_nwkKeyRotationSeen(void);

/* ss_cmd.c: command handlers of the joining side. */
void ss_cmdTransportKey(zb_buf_t *buf, const ss_apsCmdInd_t *ind);
void ss_cmdSwitchKey(zb_buf_t *buf, const ss_apsCmdInd_t *ind);
void ss_cmdConfirmKey(zb_buf_t *buf, const ss_apsCmdInd_t *ind);
void ss_cmdRemoveDevice(zb_buf_t *buf, const ss_apsCmdInd_t *ind);
void ss_cmdTunnel(zb_buf_t *buf, const ss_apsCmdInd_t *ind);
/* ss_tc.c */
void ss_cmdUpdateDevice(zb_buf_t *buf, const ss_apsCmdInd_t *ind);
void ss_cmdRequestKey(zb_buf_t *buf, const ss_apsCmdInd_t *ind);
void ss_cmdVerifyKey(zb_buf_t *buf, const ss_apsCmdInd_t *ind);

#endif /* SS_INT_H */
