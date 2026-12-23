/* SPDX-License-Identifier: Apache-2.0 */
/* NWK core (nwk.md 2-6): global context, initialisation, NLME-RESET, dispatch
 * of primitives and MAC messages, the MAC confirms that only choose the
 * procedure, network status indication, stochastic address, one-second tick.
 * Who defines what: see nwk_int.h. */
#include "zbi.h"
#include "zbi_tick.h"
#include "zb_buffer.h"
#include "zb_task_queue.h"
#include "tl_zb_mac.h"
#include "nwk_int.h"
#include "nwk_ctx.h"
#include "nwk_nib.h"
#include "nwk_neighbor.h"
#include "nwk_addr_map.h"

nwk_ctx_t g_zbNwkCtx;
nwkDataIndCb_t nwk_dataIndCb;

/* NLME-RESET with warmStart FALSE waits for its MAC confirm. nlme_state_t has
 * no state for that wait, so the flag is kept here. */
static bool nwkResetPending;

/* Context to its defaults after init or reset (nwk.md 4). */
static void nwkCtxClear(void)
{
	memset(&g_zbNwkCtx, 0, sizeof(g_zbNwkCtx));
	g_zbNwkCtx.discoverRoute = 1;
}

/* Tables and timers of the layer. Nothing of them keeps running afterwards. */
static void nwkTablesClear(void)
{
	nwk_joinAbort();
	nwk_brcClear();
	tl_zbNeighborTableInit();
	tl_zbNwkAddrMapInit();
#if ZB_ROUTER_ROLE
	tl_zbNwkLinkStatusStop();
	nwk_pendClear();
	nwk_routeInit();
	nwk_conflictClear();
	nwk_permitJoinClose();
#endif
#if ZB_ED_ROLE
	keepaliveMsgSendStop();
#endif
}

/* Everything except the NIB and the persistent records. A cold clear also loads
 * the default NIB; both give a new sequence number (nwk.md 4). */
static void nwkClearAll(bool cold)
{
	nwkCtxClear();
	nwkTablesClear();
	if (cold) {
		g_zbNIB = nwkNibDefault;
		ZB_EXTPANID_ZERO(g_zbNIB.extPANId);
		g_zbNwkCtx.is_factory_new = 1;
	}
	/* nwkSecureAllFrames is TRUE by default in R22 and not part of
	 * nwkNibDefault. Without security securityLevel is 0. */
	g_zbNIB.secAllFrames = 1;
	g_zbNIB.seqNum = (u8)ZB_RANDOM();
}

void tl_zbNwkInit(u8 coldReset)
{
	nwkClearAll(coldReset != 0);
	ZB_IEEE_ADDR_COPY(g_zbNIB.ieeeAddr, NIB_IEEE_ADDRESS());
	if (coldReset == 0) {
		g_zbNIB.stackProfile = nwkNibDefault.stackProfile;
#if ZB_COORDINATOR_ROLE
		g_zbNwkCtx.is_tc = 1;
#endif
#if ZB_ROUTER_ROLE
		g_zbNwkCtx.joinAccept = 1;
#endif
		nwk_nvRestore();
	}
}

u8 is_device_factory_new(void)
{
	return g_zbNwkCtx.is_factory_new;
}

void tl_nwkDataIndRegister(nwkDataIndCb_t cb)
{
	nwk_dataIndCb = cb;
}

/* ---- task procedure ---------------------------------------------------- */

static void nwkHighDispatch(zb_buf_t *buf)
{
	switch (buf->hdr.id) {
	case NWK_NLDE_DATA_REQ:
		tl_zbNwkNldeDataRequestHandler(buf);
		break;
	case NWK_NLME_NWK_DISCOVERY_REQ:
		tl_zbNwkNlmeNwkDiscRequestHandler(buf);
		break;
	case NWK_NLME_JOIN_REQ:
		tl_zbNwkNlmeJoinRequestHandler(buf);
		break;
	case NWK_NLME_ED_SCAN_REQ:
		tl_zbNwkNlmeEDScanRequestHandler(buf);
		break;
	case NWK_NLME_LEAVE_REQ:
		tl_zbNwkNlmeLeaveRequestHandler(buf);
		break;
	case NWK_NLME_RESET_REQ:
		tl_zbNwkNlmeResetRequestHandler(buf);
		break;
#if ZB_ED_ROLE
	case NWK_NLME_SYNC_REQ:
		tl_zbNwkNlmeSyncRequestHandler(buf);
		break;
#endif
#if ZB_ROUTER_ROLE
	case NWK_NLME_NWK_FORMATION_REQ:
		tl_zbNwkNlmeNetworkFormationRequestHandler(buf);
		break;
	case NWK_NLME_PERMIT_JOINING_REQ:
		tl_zbNwkNlmePermitJoiningRequestHandler(buf);
		break;
	case NWK_NLME_START_ROUTER_REQ:
		tl_zbNwkNlmeStartRouterRequestHandler(buf);
		break;
	case NWK_NLME_DIRECT_JOIN_REQ:
		tl_zbNwkNlmeDirectJoinRequestHandler(buf);
		break;
	case NWK_NLME_ROUTE_DISCOVERY_REQ:
		tl_zbNwkNlmeRouteDiscRequestHandler(buf);
		break;
#endif
	default:
		/* Not implemented in this role, or not a request: dropped. */
		zb_buf_free(buf);
		break;
	}
}

static void nwkMacDispatch(zb_buf_t *buf)
{
	switch (buf->hdr.id) {
	case MAC_MCPS_DATA_IND:
		tl_zbMacMcpsDataIndicationHandler(buf);
		break;
	case MAC_MCPS_DATA_CNF:
		tl_zbMacMcpsDataConfirmHandler(buf);
		break;
	case MAC_MLME_BEACON_NOTIFY_IND:
		tl_zbMacMlmeBeaconNotifyIndicationHandler(buf);
		break;
	case MAC_MLME_SCAN_CNF:
		tl_zbMacMlmeScanConfirmHandler(buf);
		break;
	case MAC_MLME_ASSOCIATE_CNF:
		tl_zbMacMlmeAssociateConfirmHandler(buf);
		break;
	case MAC_MLME_RESET_CNF:
		tl_zbMacMlmeResetConfirmHandler(buf);
		break;
	case MAC_MLME_START_CNF:
		tl_zbMacMlmeStartConfirmHandler(buf);
		break;
	case MAC_MLME_SYNC_LOSS_IND:
		tl_zbMacMlmeSyncLossIndicationHandler(buf);
		break;
#if ZB_ROUTER_ROLE
	case MAC_MLME_ASSOCIATE_IND:
		tl_zbMacMlmeAssociateIndicationHandler(buf);
		break;
	case MAC_MLME_COMM_STATUS_IND:
		tl_zbMacMlmeCommStatusIndicationHandler(buf);
		break;
	case MAC_MLME_ORPHAN_IND:
		tl_zbMacMlmeOrphanIndicationHandler(buf);
		break;
	case MAC_MLME_POLL_IND:
		tl_zbMacMlmePollIndicationHandler(buf);
		break;
#endif
#if ZB_ED_ROLE
	case MAC_MLME_POLL_CNF:
		tl_zbMacMlmePollConfirmHandler(buf);
		break;
#endif
	default:
		/* Also the indications the end device does not act on. */
		zb_buf_free(buf);
		break;
	}
}

void tl_zbNwkTaskProc(void)
{
	tl_zb_task_t t;

	tl_zbTaskQPop(TL_Q_HIGH2NWK, &t);
	if (t.data != NULL) {
		nwkHighDispatch((zb_buf_t *)t.data);
	}
	tl_zbTaskQPop(TL_Q_MAC2NWK, &t);
	if (t.data != NULL) {
		nwkMacDispatch((zb_buf_t *)t.data);
	}
}

/* ---- NLME-RESET (nwk.md 4) ---------------------------------------------- */

void tl_zbNwkNlmeResetRequestHandler(void *arg)
{
	zb_buf_t *buf = (zb_buf_t *)arg;
	nlme_reset_req_t req;
	nlme_reset_cnf_t cnf;
	mac_mlme_reset_req_t macReq;

	memcpy(&req, buf->buf, sizeof(req));
	cnf.status = NWK_STATUS_SUCCESS;

	if (g_zbNwkCtx.state != NLME_STATE_IDLE || g_zbNwkCtx.joined || nwkResetPending) {
		cnf.status = NWK_STATUS_INVALID_REQUEST;
	} else if (req.warmStart) {
		/* Keeps NIB, address map and neighbour entries. */
		tl_zbAdditionNeighborReset();
#if ZB_ROUTER_ROLE
		nwk_routeInit();
#endif
	} else {
		/* The buffer goes to MAC and comes back as its confirm. */
		macReq.setAsDefault = true;
		memcpy(buf->buf, &macReq, sizeof(macReq));
		nwkResetPending = true;
		if (tl_zbMacResetRequest(buf) == ZB_RET_OK) {
			return;
		}
		nwkResetPending = false;
		cnf.status = NWK_STATUS_INVALID_REQUEST;
	}
	memcpy(buf->buf, &cnf, sizeof(cnf));
	TL_SCHEDULE_TASK(zdo_nlmeResetCnf, buf);
}

void tl_zbMacMlmeResetConfirmHandler(void *arg)
{
	zb_buf_t *buf = (zb_buf_t *)arg;
	mac_mlme_reset_conf_t macCnf;
	nlme_reset_cnf_t cnf;

	memcpy(&macCnf, buf->buf, sizeof(macCnf));
	if (!nwkResetPending) {
		zb_buf_free(buf);
		return;
	}
	nwkResetPending = false;
	nwkClearAll(true);
	ZB_IEEE_ADDR_COPY(g_zbNIB.ieeeAddr, NIB_IEEE_ADDRESS());
	cnf.status =
		(macCnf.status == MAC_SUCCESS) ? NWK_STATUS_SUCCESS : MAC_STA_DISABLE_TRX_FAILURE;
	memcpy(buf->buf, &cnf, sizeof(cnf));
	TL_SCHEDULE_TASK(zdo_nlmeResetCnf, buf);
}

/* ---- MAC confirms that only select the procedure ------------------------ */

void tl_zbMacMlmeScanConfirmHandler(void *arg)
{
	zb_buf_t *buf = (zb_buf_t *)arg;

	switch (g_zbNwkCtx.state) {
	case NLME_STATE_DISC:
	case NLME_STATE_ED_SCAN:
		nwk_discScanCnf(buf);
		break;
	case NLME_STATE_REJOIN:
	case NLME_STATE_DIRECT_JOIN:
		nwk_joinScanCnf(buf);
		break;
#if ZB_ROUTER_ROLE
	case NLME_STATE_FORMATION:
		nwk_formationScanCnf(buf);
		break;
#endif
	default:
		zb_buf_free(buf);
		break;
	}
}

void tl_zbMacMlmeStartConfirmHandler(void *arg)
{
	zb_buf_t *buf = (zb_buf_t *)arg;

#if ZB_ROUTER_ROLE
	switch (g_zbNwkCtx.state) {
	case NLME_STATE_FORMATION:
	case NLME_STATE_ROUTER_START:
		nwk_formationStartCnf(buf);
		return;
	case NLME_STATE_PANID_CONFLICT:
		nwk_panIdStartCnf(buf);
		return;
	default:
		break;
	}
#endif
	zb_buf_free(buf);
}

void tl_zbMacMlmeSyncLossIndicationHandler(void *arg)
{
	/* Not used in beaconless networks: nothing is reported. */
	zb_buf_free((zb_buf_t *)arg);
}

/* ---- network status (nwk.md 5) ------------------------------------------ */

void tl_zbNwkNlmeNwkStatusInd(void *arg, u16 nwkAddr, nwk_statusCode_t status)
{
	zb_buf_t *buf = (zb_buf_t *)arg;
	nlme_nwkStatus_ind_t ind;

	ind.nwkAddr = nwkAddr;
	ind.status = (u8)status;
	memcpy(buf->buf, &ind, sizeof(ind));
	TL_SCHEDULE_TASK(zdo_nlmeStatusInd, buf);
}

#if ZB_ED_ROLE
/* Received network status command: the end device only reports it. The
 * fields are read as arguments before the buffer is reused. */
void nwk_statusCmd(nwk_rx_t *rx, const nwkCmd_t *cmd)
{
	tl_zbNwkNlmeNwkStatusInd(rx->buf, cmd->nwkStatus.dstAddr,
				 (nwk_statusCode_t)cmd->nwkStatus.statusCode);
}
#endif

/* ---- addresses and tick ------------------------------------------------- */

u16 tl_zbNwkStochasticAddrCal(void)
{
	u16 addr;
	u16 idx;

	do {
		/* 1 .. 0xfff7 */
		addr = (u16)(1 + zb_random() % 0xfff7);
	} while (addr == NIB_NETWORK_ADDRESS() || tl_idxByShortAddr(&idx, addr) == 0);
	return addr;
}

void nwk_secondTick(void)
{
#if ZB_ROUTER_ROLE
	nwk_routeSecondTick();
	nwk_parentSecondTick();
	nwk_pendSecondTick();
#endif
	nwk_brcSecondTick();
}
