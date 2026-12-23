/* SPDX-License-Identifier: Apache-2.0 */
/* APS security commands as seen by a joining device (ss.md 8.1, 8.4, 8.6 to
 * 8.9), the dispatch of every received command to the handler of its role
 * (ss.md 8, general rules), the key rotation rule (ss.md 8.1, 6.2), and the
 * requests of the application that a joining device sends: Request-Key
 * (ss.md 8.5) and the factory-new pre-configured key (ss.md 4.1).
 * Verify-Key is sent from here too (ss.md 8.7). Trust Center side: ss_tc.c.
 *
 * Ownership: ss_apsCmdHandle consumes the buffer it is given and frees it
 * when the handler returns. Handlers read ind->cmd and never keep it. */

#include "ss_int.h"
#include "security_service.h"
#include "zb_buffer.h"
#include "ev_timer.h"
#include "zdo_api.h"
#include "zb_api.h"
#include "bdb.h"
#include "nwk.h"
#include "nwk_nib.h"
#include "nwk_neighbor.h"
#include "nwk_addr_map.h"
#include "tl_zb_mac.h"
#include "aps_api.h"

/* Routers that are not coordinators relay Transport-Keys (ss.md 8.1). */
#define SS_IS_ROUTER (ZB_ROUTER_ROLE && !ZB_COORDINATOR_ROLE)

#define SS_CMD_TRANSPORT_KEY 0x05
#define SS_CMD_UPDATE_DEVICE 0x06
#define SS_CMD_REMOVE_DEVICE 0x07
#define SS_CMD_REQUEST_KEY   0x08
#define SS_CMD_SWITCH_KEY    0x09
#define SS_CMD_TUNNEL        0x0E
#define SS_CMD_VERIFY_KEY    0x0F
#define SS_CMD_CONFIRM_KEY   0x10

/* Layouts (ss.md 8.1, 8.4, 8.5, 8.6, 8.7, 8.8, 8.9). */
#define SS_TK_KEY      2
#define SS_TK_NWK_LEN  35 /* network key */
#define SS_TK_NWK_SEQ  18
#define SS_TK_NWK_DST  19
#define SS_TK_NWK_SRC  27
#define SS_TK_LINK_LEN 34 /* TC link key */
#define SS_TK_LINK_DST 18
#define SS_TK_LINK_SRC 26
#define SS_RM_LEN      9
#define SS_RK_LEN      2
#define SS_VK_LEN      26
#define SS_CK_LEN      11
#define SS_SW_LEN      2
#define SS_TUNNEL_MIN  (9 + 2 + SS_APS_AUX_MAX + 1 + SS_MIC_LEN)
#define SS_IEEE_LEN    8

/* Set by a broadcast network key that was not adopted because of "use TC
 * security on network key rotation" (ss.md 8.1). */
static bool s_rotationPending;

#if !ZB_COORDINATOR_ROLE

/* Verify-Key timer of the key under negotiation (ss.md 8.1): ssTimeoutPeriod. */
static ev_timer_event_t s_devKeyTimer;
static int devKeyTimeoutCb(void *data);

static bool isZero(const u8 *p, u8 n)
{
	u8 i;

	for (i = 0; i < n; i++) {
		if (p[i] != 0) {
			return FALSE;
		}
	}
	return TRUE;
}

static bool isAllOnes(const u8 *p, u8 n)
{
	u8 i;

	for (i = 0; i < n; i++) {
		if (p[i] != 0xff) {
			return FALSE;
		}
	}
	return TRUE;
}

static bool ownIeee(const u8 *ieee)
{
	return ZB_IEEE_ADDR_CMP(ieee, NIB_IEEE_ADDRESS());
}

/* Short address of an extended address from the address map. */
static bool shortByExt(const u8 *ext, u16 *shortAddr)
{
	u16 i, n = (u16)zb_addressTableNumGet();

	for (i = 0; i < n; i++) {
		const tl_zb_addr_map_entry_t *e = tl_zbNwkAddrMapEntryGet(i);

		if (e != NULL && e->used && ZB_IEEE_ADDR_CMP(e->extAddr, ext)) {
			*shortAddr = e->shortAddr;
			return TRUE;
		}
	}
	return FALSE;
}

/* A key is newer if (its sequence number - the active one) modulo 256 is in
 * 1..127 (ss.md 6.2). */
static bool keyNewer(u8 seq, u8 active)
{
	u8 d = (u8)(seq - active);

	return d >= 1 && d <= 127;
}

/* Network key slot: the active one or the alternate one. */
static ss_material_set_t *nwkSlot(bool active)
{
	u8 idx = ss_ib.activeSecureMaterialIndex;

	if (!active) {
		idx ^= 1;
	}
	return &ss_ib.nwkSecurMaterialSet[idx];
}

/* Writes a network key into a slot. The caller saves ss_ib. */
static void nwkKeyPut(const u8 *key, u8 seq, bool active)
{
	ss_material_set_t *m = nwkSlot(active);

	memcpy(m->key, key, CCM_KEY_SIZE);
	m->keySeqNum = seq;
	m->keyType = SS_STANDARD_NETWORK_KEY;
	if (active) {
		ss_ib.activeKeySeqNum = seq;
	}
}

/* TRUE if key equals a network key that is already stored. */
static bool nwkKeyStored(const u8 *key, u8 seq)
{
	u8 i;

	for (i = 0; i < SECUR_N_SECUR_MATERIAL; i++) {
		const ss_material_set_t *m = &ss_ib.nwkSecurMaterialSet[i];

		/* An earlier key that comes back under a newer number is new
		 * again. */
		if (memcmp(m->key, key, CCM_KEY_SIZE) == 0 &&
		    (m->keySeqNum == seq || !keyNewer(seq, ss_ib.activeKeySeqNum))) {
			return TRUE;
		}
	}
	return FALSE;
}

/* A frame is from the Trust Center (ss.md 8, general rules). srcField is the
 * IEEE source field of the command, NULL if it has none. */
static bool fromTc(const ss_apsCmdInd_t *ind, const u8 *srcField)
{
	const u8 *tc = ss_ib.trust_center_address;

	if (ZB_IEEE_ADDR_IS_ZERO(tc)) {
		return FALSE;
	}
	if (ind->apsSecured) {
		/* The address chose the key. The sender writes it, so an
		 * all-zero one is not taken for "unknown". */
		return ZB_IEEE_ADDR_CMP(ind->sec.srcExt, tc);
	}
	if (!ind->nwkSecured) {
		return FALSE;
	}
	if (srcField != NULL) {
		return ZB_IEEE_ADDR_CMP(srcField, tc);
	}
	return ind->srcAddr == 0x0000;
}

static void devKeyTimerStart(void)
{
	if (ev_timer_exist(&s_devKeyTimer)) {
		ev_unon_timer(&s_devKeyTimer);
	}
	s_devKeyTimer.cb = devKeyTimeoutCb;
	s_devKeyTimer.data = NULL;
	ev_on_timer(&s_devKeyTimer, ss_ib.ssTimeoutPeriod);
}

static void devKeyTimerStop(void)
{
	if (ev_timer_exist(&s_devKeyTimer)) {
		ev_unon_timer(&s_devKeyTimer);
	}
}

/* The key under negotiation was not confirmed in time (ss.md 8.1). */
static int devKeyTimeoutCb(void *data)
{
	(void)data;
	ss_pendingKeyDrop();
	bdb_retrieveTcLinkKeyDone(ZDO_TIMEOUT);
	return 0;
}

/* Verify-Key to the TC: own IEEE address and the keyed hash of the key
 * under negotiation (ss.md 8.7). */
static void sendVerifyKey(u16 tcShort, const u8 *key)
{
	u8 cmd[SS_VK_LEN];
	aps_cmdReq_t req;

	memset(cmd, 0, sizeof(cmd));
	cmd[0] = SS_CMD_VERIFY_KEY;
	cmd[1] = SS_TC_LINK_KEY;
	memcpy(cmd + 2, NIB_IEEE_ADDRESS(), SS_IEEE_LEN);
	ss_keyedHash(key, SS_HASH_INPUT_VERIFY, cmd + 10);

	memset(&req, 0, sizeof(req));
	req.dstAddr = tcShort;
	req.cmd = cmd;
	req.len = SS_VK_LEN;
	req.handle = APS_CMD_HANDLE_VERIFY_KEY;
	req.nwkSecure = TRUE;
	req.ackRequest = TRUE;
	aps_cmdSend(&req);
}

/* A router relays a Transport-Key that is for one of its children, unchanged
 * and without security (ss.md 8.1). */
#if SS_IS_ROUTER
static void relayKey(const ss_apsCmdInd_t *ind, const u8 *srcField, u8 *dst)
{
	tl_zb_normal_neighbor_entry_t *e;
	aps_cmdReq_t req;
	u16 child = 0;

	if (!fromTc(ind, srcField)) {
		return;
	}
	e = tl_zbNeighborTableSearchFromExtAddr(&child, dst, NULL);
	if (e == NULL ||
	    (e->relationship != NEIGHBOR_IS_CHILD && e->relationship != NEIGHBOR_IS_UNAUTH_CHILD)) {
		return;
	}
	memset(&req, 0, sizeof(req));
	req.dstAddr = child;
	req.cmd = ind->cmd;
	req.len = ind->len;
	req.handle = APS_CMD_HANDLE_TXKEYCMD_RELAY;
	req.apsSecure = FALSE;
	req.nwkSecure = FALSE;
	req.noRouteDiscovery = TRUE;
	req.radius = 1;
	aps_cmdSend(&req);
}
#endif

/* Network key (ss.md 8.1, "Reception of a network key"). */
static void transportNwkKey(const ss_apsCmdInd_t *ind)
{
	u8 *c = ind->cmd;
	u8 *key = c + SS_TK_KEY;
	u8 seq = c[SS_TK_NWK_SEQ];
	u8 *dst = c + SS_TK_NWK_DST;
	u8 *src = c + SS_TK_NWK_SRC;
	bool broadcast = !ZBI_IS_UNICAST(ind->dstAddr);
	u16 parentShort;

	if (!aps_ib.aps_authenticated) {
		/* Joining: from the parent, APS-secured with its key-transport key. */
		parentShort = tl_zbNeighborParentShortAddrGet();
		if (!ind->apsSecured || ind->sec.keyId != SS_KEYID_KEY_TRANSPORT ||
		    ind->srcAddr != parentShort) {
			return;
		}
		if (!isZero(dst, SS_IEEE_LEN) && !ownIeee(dst)) {
			return;
		}
		if (isAllOnes(src, SS_IEEE_LEN)) {
			ss_securityModeSet(SS_SEMODE_DISTRIBUTED);
		} else {
			u8 parentExt[SS_IEEE_LEN];
			bool parentIsSource =
				ind->srcAddr != 0x0000 &&
				zb_address_ieee_by_short(ind->srcAddr, parentExt) == 0 &&
				ZB_IEEE_ADDR_CMP(parentExt, src);

			if (parentIsSource) {
				ss_securityModeSet(SS_SEMODE_DISTRIBUTED);
			} else {
				u16 ref = 0;

				/* The TC is the coordinator: short address 0x0000 (ss.md 8.1). */
				if (tl_zbNwkAddrMapAdd(0x0000, src, &ref) != NWK_STATUS_SUCCESS) {
					return;
				}
				ss_securityModeSet(SS_SEMODE_CENTRALIZED);
				memcpy(ss_ib.trust_center_address, src, SS_IEEE_LEN);
			}
		}
		if (!(ss_ib.preConfiguredKeyType & SS_PRECONFIGURED_NWKKEY) &&
		    !isZero(key, CCM_KEY_SIZE)) {
			nwkKeyPut(key, seq, TRUE);
		}
		aps_ib.aps_authenticated = 1;
		zdo_ssInfoSaveToFlash();
		zdo_ssAuthDone();
		return;
	}

	/* Authenticated: the alternate key, from the TC only, never in a
	 * distributed network. A broadcast needs NWK security alone (4.4.1.5). */
	if (ss_securityModeIsDistributed()) {
		return;
	}
	if (!broadcast && !ind->apsSecured) {
		return;
	}
	if (!fromTc(ind, src)) {
		return;
	}
	if (isZero(key, CCM_KEY_SIZE) || nwkKeyStored(key, seq)) {
		return;
	}
	if (zdo_af_get_use_tc_sec_on_nwk_key_rotation() && broadcast && !ind->apsSecured) {
		s_rotationPending = TRUE;
		return;
	}
	nwkKeyPut(key, seq, FALSE);
	zdo_ssInfoSaveToFlash();
}

/* TC link key (ss.md 8.1, "Reception of a TC link key"). */
static void transportTcKey(const ss_apsCmdInd_t *ind)
{
	u8 *c = ind->cmd;
	u8 *dst = c + SS_TK_LINK_DST;
	u8 *src = c + SS_TK_LINK_SRC;
	ss_dev_pair_set_t *kp = &g_ssDevKeyPair.keyPair;

	if (ss_securityModeIsDistributed()) {
		return;
	}
	if (!ownIeee(dst) || !ind->apsSecured || !fromTc(ind, src)) {
		return;
	}
	if (isZero(c + SS_TK_KEY, CCM_KEY_SIZE)) {
		return;
	}

	memset(kp, 0, sizeof(*kp));
	memcpy(kp->device_address, src, SS_IEEE_LEN);
	memcpy(kp->linkKey, c + SS_TK_KEY, CCM_KEY_SIZE);
	kp->keyAttr = SS_UNVERIFIED_KEY;
	kp->apsLinkKeyType = SS_UNIQUE_LINK_KEY;
	kp->used = 1;
	ss_ib.tcLinkKeyType = SS_UNIQUE_LINK_KEY;
	g_ssDevKeyPair.pTimeoutEvt = &s_devKeyTimer;
	devKeyTimerStart();
	sendVerifyKey(ind->srcAddr, kp->linkKey);
}

/* Transport-Key (ss.md 8.1). */
static void cmdTransportKey(const ss_apsCmdInd_t *ind)
{
	u8 *c = ind->cmd;
	u8 *dst;
	u8 *src;
	u8 need;

	if (ind->len < 2) {
		return;
	}
	if (c[1] == SS_STANDARD_NETWORK_KEY) {
		need = SS_TK_NWK_LEN;
		dst = c + SS_TK_NWK_DST;
		src = c + SS_TK_NWK_SRC;
	} else if (c[1] == SS_TC_LINK_KEY) {
		need = SS_TK_LINK_LEN;
		dst = c + SS_TK_LINK_DST;
		src = c + SS_TK_LINK_SRC;
	} else {
		/* Application link keys are out of scope. */
		return;
	}
	if (ind->len < need) {
		return;
	}
	if (!isZero(dst, SS_IEEE_LEN) && !ownIeee(dst)) {
#if SS_IS_ROUTER
		relayKey(ind, src, dst);
#endif
		return;
	}
	if (c[1] == SS_STANDARD_NETWORK_KEY) {
		transportNwkKey(ind);
	} else {
		transportTcKey(ind);
	}
}

/* Switch-Key (ss.md 8.9). */
static void cmdSwitchKey(const ss_apsCmdInd_t *ind)
{
	u8 seq;
	ss_material_set_t *alt;

	if (ind->len < SS_SW_LEN || !ind->nwkSecured || !fromTc(ind, NULL)) {
		return;
	}
	if (ss_securityModeIsDistributed()) {
		return;
	}
	if (s_rotationPending) {
		/* The key was not adopted: rejoin the Trust Center instead (ss.md 8.1). */
		s_rotationPending = FALSE;
		zdo_ssRejoinNeeded();
		return;
	}
	seq = ind->cmd[1];
	alt = nwkSlot(FALSE);
	if (!keyNewer(seq, ss_ib.activeKeySeqNum)) {
		return;
	}
	if (isZero(alt->key, CCM_KEY_SIZE) || alt->keySeqNum != seq) {
		/* The key was missed, by a sleeping device for instance: the
		 * Trust Center has to give it (R22 4.7.3.10.2). */
		zdo_ssRejoinNeeded();
		return;
	}
	ss_nwkKeySwitch();
}

/* Remove-Device (ss.md 8.4). A router obeys only the TC with APS security. */
#if SS_IS_ROUTER
static void cmdRemoveDevice(const ss_apsCmdInd_t *ind)
{
	zb_buf_t *buf;
	nlme_leave_req_t req;

	if (ind->len < SS_RM_LEN || !ind->apsSecured || !ind->nwkSecured || !fromTc(ind, NULL)) {
		return;
	}
	if (ownIeee(ind->cmd + 1)) {
		zdo_ssLeaveSelf();
		return;
	}
	/* A child as target: NWK is asked to make it leave, without its children
	 * and without rejoin. */
	buf = zb_buf_allocate();
	if (buf == NULL) {
		return;
	}
	memset(&req, 0, sizeof(req));
	memcpy(req.deviceAddr, ind->cmd + 1, SS_IEEE_LEN);
	req.removeChildren = FALSE;
	req.rejoin = FALSE;
	memcpy(buf->buf, &req, sizeof(req));
	if (tl_zbPrimitivePost(TL_Q_HIGH2NWK, NWK_NLME_LEAVE_REQ, buf) != ZB_RET_OK) {
		zb_buf_free(buf);
	}
}

/* Tunnel (ss.md 8.6): the inner APDU goes unchanged to the child. */
static void cmdTunnel(const ss_apsCmdInd_t *ind)
{
	tl_zb_normal_neighbor_entry_t *e;
	u16 child = 0;

	if (ind->len < SS_TUNNEL_MIN || !fromTc(ind, NULL)) {
		return;
	}
	e = tl_zbNeighborTableSearchFromExtAddr(&child, ind->cmd + 1, NULL);
	if (e == NULL ||
	    (e->relationship != NEIGHBOR_IS_CHILD && e->relationship != NEIGHBOR_IS_UNAUTH_CHILD)) {
		return;
	}
	aps_relaySend(child, ind->cmd + 9, (u8)(ind->len - 9), APS_CMD_HANDLE_TXKEYCMD_RELAY);
}
#endif

/* Confirm-Key from the TC (ss.md 8.8). */
static void cmdConfirmKey(const ss_apsCmdInd_t *ind)
{
	u8 *c = ind->cmd;
	ss_dev_pair_set_t *pending;
	ss_dev_pair_set_t kp;

	if (ind->len < SS_CK_LEN || !ZBI_IS_UNICAST(ind->dstAddr) || !ownIeee(c + 3)) {
		return;
	}
	if (c[2] != SS_TC_LINK_KEY || ss_securityModeIsDistributed() || !fromTc(ind, NULL)) {
		return;
	}
	pending = ss_pendingKey(ss_ib.trust_center_address);
	if (pending == NULL) {
		return;
	}
	kp = *pending;

	if (c[1] == 0) {
		/* Success: only with APS security, and by the key under negotiation.
		 * pendingKey: the key under negotiation verified the frame.
		 * */
		if (!ind->apsSecured || !ind->sec.pendingKey ||
		    !ZB_IEEE_ADDR_CMP(ind->sec.srcExt, ss_ib.trust_center_address)) {
			return;
		}
		kp.keyAttr = SS_VERIFIED_KEY;
		kp.incomingFrameCounter = ss_pairCounterGet(ss_ib.trust_center_address);
		ss_devKeyPairDelete(kp.device_address);
		ss_devKeyPairSave(&kp);
	}
	ss_pendingKeyDrop();
	devKeyTimerStop();
	bdb_retrieveTcLinkKeyDone(c[1]);
}

#endif /* !ZB_COORDINATOR_ROLE */

/* Entry point of every received APS command (aps.md 7.6). */
void ss_apsCmdHandle(zb_buf_t *buf, const ss_apsCmdInd_t *ind)
{
	if (ind->len > 0) {
		switch (ind->cmd[0]) {
#if !ZB_COORDINATOR_ROLE
		case SS_CMD_TRANSPORT_KEY:
			cmdTransportKey(ind);
			break;
		case SS_CMD_SWITCH_KEY:
			cmdSwitchKey(ind);
			break;
		case SS_CMD_CONFIRM_KEY:
			cmdConfirmKey(ind);
			break;
#endif
#if SS_IS_ROUTER
		case SS_CMD_REMOVE_DEVICE:
			cmdRemoveDevice(ind);
			break;
		case SS_CMD_TUNNEL:
			cmdTunnel(ind);
			break;
#endif
#if ZB_COORDINATOR_ROLE
		case SS_CMD_UPDATE_DEVICE:
			ss_cmdUpdateDevice(buf, ind);
			break;
		case SS_CMD_REQUEST_KEY:
			ss_cmdRequestKey(buf, ind);
			break;
		case SS_CMD_VERIFY_KEY:
			ss_cmdVerifyKey(buf, ind);
			break;
#endif
		default:
			break;
		}
	}
	zb_buf_free(buf);
}

/* ss.md 8.1: a frame named a key in neither slot, or verified under the
 * alternate newer key; a pending rotation becomes a TC rejoin. */
void ss_nwkKeyRotationSeen(void)
{
	if (s_rotationPending) {
		s_rotationPending = FALSE;
		zdo_ssRejoinNeeded();
	}
}

/* ---- requests of the application ----------------------------------------- */

/* Request-Key (ss.md 8.5). Only a joining device sends it. */
u8 zb_apsmeRequestKeyReq(ss_apsmeRequestKeyReq_t *pRequestKeyReq)
{
#if ZB_COORDINATOR_ROLE
	(void)pRequestKeyReq;
	return ZDO_NOT_SUPPORTED;
#else
	u8 cmd[SS_RK_LEN + SS_IEEE_LEN];
	u8 len;
	u16 dst;
	aps_cmdReq_t req;

	if (pRequestKeyReq == NULL || !ss_ib.tcPolicy.updateTCLKrequired ||
	    ss_securityModeIsDistributed()) {
		return ZDO_NOT_PERMITTED;
	}
	cmd[0] = SS_CMD_REQUEST_KEY;
	cmd[1] = pRequestKeyReq->keyType;
	if (pRequestKeyReq->keyType == SS_KEYREQ_TYPE_TCLK) {
		len = SS_RK_LEN;
	} else if (pRequestKeyReq->keyType == SS_KEYREQ_TYPE_APPLK) {
		len = SS_RK_LEN + SS_IEEE_LEN;
		memcpy(cmd + SS_RK_LEN, pRequestKeyReq->partnerAddr, SS_IEEE_LEN);
	} else {
		return ZDO_NOT_PERMITTED;
	}
	if (pRequestKeyReq->dstAddrMode == ZB_ADDR_16BIT_DEV_OR_BROADCAST) {
		dst = pRequestKeyReq->dstAddr.shortAddr;
	} else if (pRequestKeyReq->dstAddrMode == ZB_ADDR_64BIT_DEV) {
		if (!shortByExt(pRequestKeyReq->dstAddr.extAddr, &dst)) {
			return ZDO_NOT_PERMITTED;
		}
	} else {
		return ZDO_NOT_PERMITTED;
	}

	memset(&req, 0, sizeof(req));
	req.dstAddr = dst;
	memcpy(req.dstExt, ss_ib.trust_center_address, SS_IEEE_LEN);
	req.cmd = cmd;
	req.len = len;
	req.handle = APS_CMD_HANDLE_REQUEST_KEY;
	req.apsSecure = TRUE;
	req.keyId = SS_KEYID_DATA;
	req.nwkSecure = TRUE;
	return aps_cmdSend(&req) ? ZDO_SUCCESS : ZDO_NOT_PERMITTED;
#endif
}

/* Factory-new device with a pre-configured network key (ss.md 4.1). */
void zb_preConfigNwkKey(u8 *nwkKey, bool enTransKey)
{
#if !ZB_COORDINATOR_ROLE
	if (nwkKey == NULL || !is_device_factory_new()) {
		return;
	}
	ss_nwkKeyStore(nwkKey);
	ss_ib.preConfiguredKeyType |= SS_PRECONFIGURED_NWKKEY;
	if (!enTransKey) {
		aps_ib.aps_authenticated = 1;
	}
#else
	(void)nwkKey;
	(void)enTransKey;
#endif
}
