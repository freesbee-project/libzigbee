/* SPDX-License-Identifier: Apache-2.0 */
/* Joining, parent side (nwk-join.md 4, 7, 9.1 and the child ageing of 2.2):
 * permit joining, direct join, association, rejoin and orphan indications,
 * communication status, poll indication, child keepalive and child timeouts.
 * Who defines what: see nwk_int.h. The orphan and poll indication handlers
 * exist in every role; the end device releases their buffers. */
#include "zbi.h"
#include "zb_buffer.h"
#include "zb_task_queue.h"
#include "tl_zb_mac.h"
#include "tl_zb_mac_pib.h"
#include "nwk_int.h"
#include "nwk_ctx.h"
#include "nwk_nib.h"
#include "nwk_neighbor.h"
#include "nwk_addr_map.h"
#include "security_service.h"

#if ZB_ROUTER_ROLE

/* Rejoin responses whose delivery is still awaited (nwk_rejoinRspDone). The
 * indication belongs to the response buffer, so it is kept with it. A full
 * table sends the response without the indication. */
#define NWK_REJOIN_SLOTS 4

typedef struct {
	zb_buf_t *buf; /* NULL when free */
	nlme_join_ind_t ind;
} _attribute_aligned_(4) nwkRejoinSlot_t;

static nwkRejoinSlot_t rejoinSlot[NWK_REJOIN_SLOTS];

/* Permit joining countdown, seconds (nwk-join.md 7). permitTimed is FALSE
 * for the open-ended value 0xff. */
static bool permitTimed;
static u8 permitLeft;

/* Capability of a child whose record is known, for NLME-JOIN.indication. */
static capability_info_t capOf(const tl_zb_normal_neighbor_entry_t *e)
{
	capability_info_t c;

	memset(&c, 0, sizeof(c));
	c.devType = (e->deviceType == NWK_DEVICE_TYPE_ROUTER) ? 1 : 0;
	c.rcvOnWhenIdle = e->rxOnWhileIdle ? 1 : 0;
	return c;
}

/* Neighbour record of a new child, or of a known one replaced by a new
 * join. Only the fields a join decides are set; the rest stays zero. */
static void childFill(tl_zb_normal_neighbor_entry_t *e, u16 addrIdx, const capability_info_t *cap,
		      u8 relationship, u8 lqi)
{
	memset(e, 0, sizeof(*e));
	e->addrmapIdx = addrIdx;
	e->relationship = relationship;
	e->deviceType = cap->devType ? NWK_DEVICE_TYPE_ROUTER : NWK_DEVICE_TYPE_ED;
	e->rxOnWhileIdle = cap->rcvOnWhenIdle ? 1 : 0;
	e->depth = (u8)(g_zbNIB.depth + 1);
	e->lqi = lqi;
	if (relationship == NEIGHBOR_IS_UNAUTH_CHILD) {
		/* Table life time in ms, the record counts seconds. */
		e->authTimeout = (NWK_UNAUTH_CHILD_TABLE_LIFE_TIME + 999) / 1000;
	}
	if (e->deviceType == NWK_DEVICE_TYPE_ED) {
		e->devTimeout = REQUESTED_TIMEOUT_VALUE_GET(g_zbNIB.endDevTimeoutDefault);
		e->timeoutCnt = e->devTimeout;
	}
	e->outgoingCost = nwk_linkCost(e);
}

/* TRUE when the record has the same device type as a join request. */
static bool sameDeviceType(const tl_zb_normal_neighbor_entry_t *e, const capability_info_t *cap)
{
	return (e->deviceType == NWK_DEVICE_TYPE_ROUTER) == (cap->devType != 0);
}

/* Reuses buf for NLME-JOIN.indication and posts it to ZDO. */
static void joinIndPost(zb_buf_t *buf, const nlme_join_ind_t *ind)
{
	memcpy(buf->buf, ind, sizeof(*ind));
	TL_SCHEDULE_TASK(zdo_nlmeJoinInd, buf);
}

/* Short address for a join request from an unknown or re-typed device: its
 * own address when it is valid and not used by another device, else a new
 * random one (nwk-join.md 4.2). */
static u16 rejoinAddr(u16 src, const addrExt_t ext)
{
	u16 idx = 0;
	addrExt_t known;

	if (ZBI_IS_UNICAST(src) && src != 0) {
		if (tl_idxByShortAddr(&idx, src) != 0) {
			/* Not in the address map. */
			return src;
		}
		tl_zbExtAddrByIdx(idx, known);
		if (memcmp(known, ext, sizeof(addrExt_t)) == 0) {
			return src;
		}
	}
	return tl_zbNwkStochasticAddrCal();
}

/* Index of the slot that holds buf, or -1. */
static int rejoinSlotFind(zb_buf_t *buf)
{
	u8 i;

	for (i = 0; i < NWK_REJOIN_SLOTS; i++) {
		if (rejoinSlot[i].buf == buf) {
			return (int)i;
		}
	}
	return -1;
}

/* Keeps the indication of a rejoin response that is being sent. */
static void rejoinSlotAdd(zb_buf_t *buf, const nlme_join_ind_t *ind)
{
	u8 i;

	for (i = 0; i < NWK_REJOIN_SLOTS; i++) {
		if (rejoinSlot[i].buf == NULL) {
			rejoinSlot[i].buf = buf;
			rejoinSlot[i].ind = *ind;
			return;
		}
	}
}

/* ---- permit joining (nwk-join.md 7) ------------------------------------- */

static void permitOpen(u8 duration)
{
	g_zbMacPib.associationPermit = 1;
	g_zbNwkCtx.permit_join = 1;
	permitTimed = (duration != 0xff);
	permitLeft = duration;
}

void nwk_permitJoinClose(void)
{
	g_zbMacPib.associationPermit = 0;
	g_zbNwkCtx.permit_join = 0;
	permitTimed = false;
	permitLeft = 0;
}

void tl_zbNwkNlmePermitJoiningRequestHandler(void *arg)
{
	zb_buf_t *buf = (zb_buf_t *)arg;
	nlme_permitJoining_req_t req;
	u8 status = NWK_STATUS_SUCCESS;

	memcpy(&req, buf->buf, sizeof(req));
	if (!g_zbNwkCtx.joined || !g_zbNwkCtx.joinAccept || g_zbNIB.capabilityInfo.devType == 0) {
		status = NWK_STATUS_INVALID_REQUEST;
	} else if (req.permitDuration == 0) {
		nwk_permitJoinClose();
	} else {
		permitOpen(req.permitDuration);
	}
	if (status == NWK_STATUS_SUCCESS) {
		nwk_beaconPayloadUpdate();
	}
	buf->buf[0] = status;
	TL_SCHEDULE_TASK(zdo_nlmePermitJoinCnf, buf);
}

/* ---- direct join (nwk-join.md 4.4) -------------------------------------- */

void tl_zbNwkNlmeDirectJoinRequestHandler(void *arg)
{
	zb_buf_t *buf = (zb_buf_t *)arg;
	nlme_directJoin_req_t req;
	nlme_directJoin_cnf_t cnf;
	tl_zb_normal_neighbor_entry_t e;
	tl_zb_normal_neighbor_entry_t *ent;
	u16 ref = 0;
	u8 relationship;

	memcpy(&req, buf->buf, sizeof(req));
	memcpy(cnf.deviceAddr, req.deviceAddr, sizeof(addrExt_t));
	cnf.status = NWK_STATUS_SUCCESS;

	if (memcmp(req.deviceAddr, g_zbMacPib.extAddress, sizeof(addrExt_t)) == 0) {
		cnf.status = NWK_STATUS_INVALID_PARAMETER;
	} else if (nwk_neTblGetByExtAddr(req.deviceAddr) != NULL) {
		cnf.status = NWK_STATUS_ALREADY_PRESENT;
	} else if (tl_zbNwkAddrMapAdd(req.nwkAddr, req.deviceAddr, &ref) != NWK_STATUS_SUCCESS) {
		cnf.status = NWK_STATUS_NEIGHBOR_TABLE_FULL;
	} else {
		relationship = req.capabilityInfo.devType ? NEIGHBOR_IS_SIBLING : NEIGHBOR_IS_CHILD;
		childFill(&e, ref, &req.capabilityInfo, relationship, 0);
		ent = tl_zbNeighborTableUpdate(&e, 0);
		if (ent == NULL) {
			cnf.status = NWK_STATUS_NEIGHBOR_TABLE_FULL;
		} else if (relationship == NEIGHBOR_IS_CHILD &&
			   ent->deviceType == NWK_DEVICE_TYPE_ED) {
			nwk_neighborStore(ent);
		}
	}
	memcpy(buf->buf, &cnf, sizeof(cnf));
	TL_SCHEDULE_TASK(zdo_nlmeDirectJoinCnf, buf);
}

/* ---- association (nwk-join.md 4.1) -------------------------------------- */

void tl_zbMacMlmeAssociateIndicationHandler(void *arg)
{
	zb_buf_t *buf = (zb_buf_t *)arg;
	zb_mlme_associate_ind_t ind;
	zb_mlme_associate_resp_t resp;
	tl_zb_normal_neighbor_entry_t *old;
	tl_zb_normal_neighbor_entry_t e;
	tl_zb_normal_neighbor_entry_t *ent;
	u16 addr;
	u16 ref = 0;
	u8 status = MAC_SUCCESS;
	u8 relationship;

	memcpy(&ind, buf->buf, sizeof(ind));
	if (g_zbMacPib.associationPermit == 0 || !g_zbNwkCtx.joined || g_zbNwkCtx.joined_pro) {
		/* No response: the MAC releases the request with the buffer. */
		zb_buf_free(buf);
		return;
	}

	old = nwk_neTblGetByExtAddr(ind.devAddress);
	if (old != NULL && sameDeviceType(old, &ind.capbilityInfo)) {
		addr = tl_zbshortAddrByIdx(old->addrmapIdx);
	} else {
		if (old != NULL) {
			nwk_neighborPurge(old);
		}
		/* ZBI_ADDR_UNASSIGNED when the device does not ask for an address;
		 * nwk-join.md 4.1 says 0xffff here, see the report. */
		addr = ind.capbilityInfo.allocAddr ? tl_zbNwkStochasticAddrCal()
						   : ZBI_ADDR_UNASSIGNED;
	}

	if (g_zbNIB.depth >= g_zbNIB.maxDepth) {
		status = MAC_STA_PAN_AT_CAPACITY;
	} else if (tl_zbNwkAddrMapAdd(addr, ind.devAddress, &ref) != NWK_STATUS_SUCCESS) {
		status = MAC_STA_PAN_AT_CAPACITY;
	} else {
		relationship =
			(ss_ib.securityLevel == 0) ? NEIGHBOR_IS_CHILD : NEIGHBOR_IS_UNAUTH_CHILD;
		childFill(&e, ref, &ind.capbilityInfo, relationship, ind.lqi);
		ent = tl_zbNeighborTableUpdate(&e, 0);
		if (ent == NULL) {
			status = MAC_STA_PAN_AT_CAPACITY;
		} else if (relationship == NEIGHBOR_IS_CHILD &&
			   ent->deviceType == NWK_DEVICE_TYPE_ED) {
			nwk_neighborStore(ent);
		}
	}
	if (status != MAC_SUCCESS) {
		addr = MAC_SHORT_ADDR_NONE;
	}

	memset(&resp, 0, sizeof(resp));
	resp.shortAddress = addr;
	memcpy(resp.devAddress, ind.devAddress, sizeof(addrExt_t));
	resp.status = status;
	memcpy(buf->buf, &resp, sizeof(resp));
	/* The buffer comes back as MAC_MLME_COMM_STATUS_IND. */
	if (tl_zbMacAssociateResponse(buf) != ZB_RET_OK) {
		zb_buf_free(buf);
	}
}

/* ---- communication status (nwk-join.md 4.1, 4.3) ------------------------ */

void tl_zbMacMlmeCommStatusIndicationHandler(void *arg)
{
	zb_buf_t *buf = (zb_buf_t *)arg;
	zb_mlme_comm_status_ind_t ind;
	nlme_join_ind_t jind;
	tl_zb_normal_neighbor_entry_t *e;

	memcpy(&ind, buf->buf, sizeof(ind));
	if (ind.status != MAC_SUCCESS && ind.status != MAC_STA_FRAME_PENDING) {
		/* Not delivered: nothing is reported, the record times out. */
		zb_buf_free(buf);
		return;
	}

	memset(&jind, 0, sizeof(jind));
	if (ind.isAssoc) {
		e = nwk_neTblGetByExtAddr(ind.dstAddr.addr.extAddr);
		jind.rejoinNwk = NLME_REJOIN_METHOD_ASSOCIATION;
		jind.secureRejoin = false;
	} else {
		e = nwk_childGet(ind.dstAddr.addr.shortAddr);
		jind.rejoinNwk = NLME_REJOIN_METHOD_DIRECT;
		jind.secureRejoin = true;
	}
	if (e == NULL) {
		zb_buf_free(buf);
		return;
	}
	tl_zbExtAddrByIdx(e->addrmapIdx, jind.extAddr);
	jind.nwkAddr = tl_zbshortAddrByIdx(e->addrmapIdx);
	jind.capabilityInfo = capOf(e);
	joinIndPost(buf, &jind);
}

#endif /* ZB_ROUTER_ROLE: the handlers below exist in every role */

#if ZB_ROUTER_ROLE
/* Leave commands queued for unknown devices that polled (nwk-join.md 8.3):
 * one per address, kept for the transaction persistence time of the MAC. */
#define NWK_UNKNOWN_POLL_SLOTS 4

typedef struct {
	bool used;
	u16 addr;
	u32 left; /* seconds */
} _attribute_aligned_(4) nwkUnknownPoll_t;

static nwkUnknownPoll_t unknownPoll[NWK_UNKNOWN_POLL_SLOTS];

/* One second passed: forget the entries whose transaction has expired. */
static void unknownPollAge(void)
{
	u8 i;

	for (i = 0; i < NWK_UNKNOWN_POLL_SLOTS; i++) {
		if (unknownPoll[i].used && --unknownPoll[i].left == 0) {
			unknownPoll[i].used = false;
		}
	}
}

/* Queues an indirect leave command (request 1, rejoin 1, no IEEE address)
 * for a polling device that is not a neighbour. Only for a joined device. */
static void unknownDevicePoll(u16 shortAddr)
{
	nwkUnknownPoll_t *slot = NULL;
	nwk_hdr_t h;
	nwkCmd_t cmd;
	nwk_frame_t f;
	u32 ttl;
	u8 i;

	if (!g_zbNwkCtx.joined) {
		return;
	}
	for (i = 0; i < NWK_UNKNOWN_POLL_SLOTS; i++) {
		if (unknownPoll[i].used && unknownPoll[i].addr == shortAddr) {
			return;
		}
		if (!unknownPoll[i].used && slot == NULL) {
			slot = &unknownPoll[i];
		}
	}
	if (slot == NULL) {
		return;
	}

	memset(&cmd, 0, sizeof(cmd));
	cmd.cmdId = NWK_CMD_LEAVE;
	cmd.leave.options.request = 1;
	cmd.leave.options.rejoin = 1;
	nwk_cmdHdrInit(&h, shortAddr, 1, NULL);
	if (!nwk_cmdFrame(&f, &h, &cmd, NWK_INTERNAL_LEAVE_REQ_CMD_INDIRECT_HANDLE)) {
		return;
	}
	/* Every poll data frame is kept for the transaction persistence time
	 * (16 ms units), rounded up, plus one second. */
	ttl = ((u32)g_zbMacPib.transactionPersistenceTime * 16 + 999) / 1000 + 1;
	slot->used = true;
	slot->addr = shortAddr;
	slot->left = ttl;
	f.flags |= NWK_TXF_INDIRECT;
	nwk_frameTransmit(&f, shortAddr);
}
#endif /* ZB_ROUTER_ROLE */

/* ---- orphan and poll indications (nwk-join.md 4.3, 8.3) ----------------- */

void tl_zbMacMlmeOrphanIndicationHandler(void *arg)
{
#if ZB_ROUTER_ROLE
	zb_buf_t *buf = (zb_buf_t *)arg;
	mac_mlme_orphan_ind_t ind;
	mac_mlme_orphan_resp_t resp;
	tl_zb_normal_neighbor_entry_t *e;

	memcpy(&ind, buf->buf, sizeof(ind));
	e = nwk_neTblGetByExtAddr(ind.orphanAddr);
	if (!g_zbNwkCtx.joined || e == NULL || e->relationship != NEIGHBOR_IS_CHILD) {
		/* Not our child: no response, the buffer is released. */
		zb_buf_free(buf);
		return;
	}
	memcpy(resp.orphanAddr, ind.orphanAddr, sizeof(addrExt_t));
	resp.shortAddr = tl_zbshortAddrByIdx(e->addrmapIdx);
	resp.associated = true;
	memcpy(buf->buf, &resp, sizeof(resp));
	/* The buffer comes back as MAC_MLME_COMM_STATUS_IND. */
	if (tl_zbMacOrphanResponse(buf) != ZB_RET_OK) {
		zb_buf_free(buf);
	}
#else
	zb_buf_free((zb_buf_t *)arg);
#endif
}

void tl_zbMacMlmePollIndicationHandler(void *arg)
{
#if ZB_ROUTER_ROLE
	zb_buf_t *buf = (zb_buf_t *)arg;
	mac_mlme_poll_ind_t ind;
	tl_zb_normal_neighbor_entry_t *e;
	u16 shortAddr;

	memcpy(&ind, buf->buf, sizeof(ind));
	zb_buf_free(buf);
	if (ind.addrMode == ZB_ADDR_16BIT_DEV_OR_BROADCAST) {
		shortAddr = ind.devAddr.shortAddr;
		if (nwk_neTblGetByShortAddr(shortAddr) == NULL) {
			/* Not a neighbour: nwk-join.md 8.3. */
			unknownDevicePoll(shortAddr);
			return;
		}
	} else {
		e = nwk_neTblGetByExtAddr(ind.devAddr.extAddr);
		if (e == NULL) {
			return;
		}
		shortAddr = tl_zbshortAddrByIdx(e->addrmapIdx);
	}
	nwk_childKeepalive(shortAddr);
#else
	zb_buf_free((zb_buf_t *)arg);
#endif
}

#if ZB_ROUTER_ROLE
/* A data poll of a known end device child is a keepalive (nwk-join.md 9.1),
 * unless the parent supports only the timeout request method. */
void nwk_childKeepalive(u16 shortAddr)
{
	tl_zb_normal_neighbor_entry_t *e = nwk_childGet(shortAddr);

	if (e == NULL || e->deviceType != NWK_DEVICE_TYPE_ED) {
		return;
	}
	if ((g_zbNIB.parentInfo & END_DEV_TIMEOUT_REQ_KEEPALIVE_BIT) != 0 &&
	    (g_zbNIB.parentInfo & MAC_DATA_POLL_KEEPALIVE_BIT) == 0) {
		return;
	}
	e->timeoutCnt = e->devTimeout;
	e->keepaliveRcvd = true;
}

/* ---- rejoin (nwk-join.md 4.2) ------------------------------------------- */

void nwk_rejoinReqCmd(nwk_rx_t *rx, const nwkCmd_t *cmd)
{
	capability_info_t cap = cmd->rejoinReq.capabilityInfo;
	addrExt_t ext;
	u16 src = rx->hdr.srcAddr;
	u16 macSrc = rx->macSrc;
	u8 lqi = rx->lqi;
	bool secured = rx->secured;
	tl_zb_normal_neighbor_entry_t *old;
	tl_zb_normal_neighbor_entry_t e;
	tl_zb_normal_neighbor_entry_t *ent;
	nlme_join_ind_t ind;
	nwkCmd_t rsp;
	nwk_hdr_t h;
	nwk_frame_t f;
	u16 addr = MAC_SHORT_ADDR_NONE;
	u16 ref = 0;
	u8 status = MAC_SUCCESS;
	u8 relationship;
	bool known;
	u32 frameCnt = 0;
	u8 keySeq = 0;

	if (!g_zbNwkCtx.joined || !rx->hdr.frameControl.srcIEEEAddr) {
		zb_buf_free(rx->buf);
		return;
	}
	memcpy(ext, rx->hdr.srcIeeeAddr, sizeof(addrExt_t));
	old = nwk_neTblGetByExtAddr(ext);
	/* The expected frame counter outlives the record: a rejoin does not
	 * make older frames fresh again (R22 4.3.1.2). */
	known = old != NULL;
	if (known) {
		frameCnt = old->incomingFrameCnt;
		keySeq = old->keySeqNum;
	}

	if (secured) {
		relationship = cap.devType ? NEIGHBOR_IS_SIBLING : NEIGHBOR_IS_CHILD;
	} else {
		/* Unsecured: a trust center rejoin, accepted as unauthenticated child. */
		relationship = NEIGHBOR_IS_UNAUTH_CHILD;
		if (ss_securityModeIsDistributed()) {
			status = MAC_STA_PAN_ACCESS_DENIED;
		} else if (old != NULL && (!sameDeviceType(old, &cap) ||
					   (old->rxOnWhileIdle != 0) != (cap.rcvOnWhenIdle != 0))) {
			status = MAC_STA_PAN_ACCESS_DENIED;
		}
	}

	if (status == MAC_SUCCESS) {
		if (old != NULL && sameDeviceType(old, &cap)) {
			addr = tl_zbshortAddrByIdx(old->addrmapIdx);
		} else {
			if (old != NULL) {
				nwk_neighborPurge(old);
			}
			addr = rejoinAddr(src, ext);
		}
		if (tl_zbNwkAddrMapAdd(addr, ext, &ref) != NWK_STATUS_SUCCESS) {
			status = MAC_STA_PAN_AT_CAPACITY;
		} else {
			childFill(&e, ref, &cap, relationship, lqi);
			if (known) {
				e.incomingFrameCnt = frameCnt;
				e.keySeqNum = keySeq;
			}
			ent = tl_zbNeighborTableUpdate(&e, 0);
			if (ent == NULL) {
				status = MAC_STA_PAN_AT_CAPACITY;
			} else if (secured && relationship == NEIGHBOR_IS_CHILD &&
				   ent->deviceType == NWK_DEVICE_TYPE_ED) {
				nwk_neighborStore(ent);
			}
		}
	}
	if (status != MAC_SUCCESS) {
		addr = MAC_SHORT_ADDR_NONE;
	}

	memset(&ind, 0, sizeof(ind));
	memcpy(ind.extAddr, ext, sizeof(addrExt_t));
	ind.nwkAddr = addr;
	ind.capabilityInfo = cap;
	ind.rejoinNwk = NLME_REJOIN_METHOD_REJOIN;
	ind.secureRejoin = secured;

	/* Everything needed is copied: the request buffer is released. */
	zb_buf_free(rx->buf);

	memset(&rsp, 0, sizeof(rsp));
	rsp.cmdId = NWK_CMD_REJOIN_RESPONSE;
	rsp.rejoinRsp.nwkAddr = addr;
	rsp.rejoinRsp.rejoinStatus = status;

	/* Radius 1, both addresses; security as in the request. */
	nwk_cmdHdrInit(&h, src, 1, ext);
	if (!nwk_cmdFrame(&f, &h, &rsp, NWK_INTERNAL_REJOIN_RESP_CMD_HANDLE)) {
		return;
	}
	f.flags = secured ? NWK_TXF_SECURE : 0;
	if (!cap.rcvOnWhenIdle) {
		/* It waits for the response with a poll (R22 3.6.1.4.2), whether
		 * or not it is in the neighbour table under this address. */
		f.flags |= NWK_TXF_INDIRECT;
	}
	if (status == MAC_SUCCESS) {
		/* Registered before the frame goes: its result may arrive at once. */
		rejoinSlotAdd(f.buf, &ind);
	}
	/* A receiver-off device polls with the address of the request. */
	nwk_frameTransmit(&f, macSrc);
}

/* Delivery of a rejoin response (nwk_txDone). The indication goes to ZDO
 * only when the response was delivered. */
void nwk_rejoinRspDone(zb_buf_t *buf, u8 status, u16 nwkDst)
{
	int i = rejoinSlotFind(buf);
	nlme_join_ind_t ind;

	(void)nwkDst;
	if (i < 0) {
		zb_buf_free(buf);
		return;
	}
	ind = rejoinSlot[i].ind;
	rejoinSlot[i].buf = NULL;
	if (status == MAC_SUCCESS || status == MAC_STA_FRAME_PENDING) {
		joinIndPost(buf, &ind);
	} else {
		zb_buf_free(buf);
	}
}

/* ---- child ageing (nwk-join.md 2.2, 9.1) -------------------------------- */

/* TRUE when the child's time is up: an unauthenticated child whose
 * authentication time ran out, or an end device child without keepalive. */
static bool childAged(tl_zb_normal_neighbor_entry_t *e)
{
	if (e->relationship == NEIGHBOR_IS_UNAUTH_CHILD) {
		return e->authTimeout != 0 && --e->authTimeout == 0;
	}
	if (e->relationship == NEIGHBOR_IS_CHILD && e->deviceType == NWK_DEVICE_TYPE_ED &&
	    e->devTimeout != 0) {
		return e->timeoutCnt != 0 && --e->timeoutCnt == 0;
	}
	return false;
}

void nwk_parentSecondTick(void)
{
	u8 i = 0;
	tl_zb_normal_neighbor_entry_t *e;

	unknownPollAge();
	if (g_zbNwkCtx.permit_join && permitTimed && permitLeft != 0) {
		if (--permitLeft == 0) {
			nwk_permitJoinClose();
			nwk_beaconPayloadUpdate();
		}
	}
	/* Purging moves the entries behind it: the same index is checked again. */
	while (i < tl_zbNeighborTableNumGet()) {
		e = tl_zbNeighborEntryGetFromIdx(i);
		if (e != NULL && childAged(e)) {
			nwk_neighborPurge(e);
		} else {
			i++;
		}
	}
}

#endif /* ZB_ROUTER_ROLE */
