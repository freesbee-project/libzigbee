/* SPDX-License-Identifier: Apache-2.0 */
/* Green Power base (gp.md 6, 7): duplicate detection over the indication
 * table, the temporary transmit channel period, alias address and tunnelling
 * delay, the alias announcement, the key-type mapping and the key selection
 * for a GP-SEC.response. Roles R and C only; empty in the end device.
 *
 * Who defines what: g_gpBaseCtx and every function of gp_base.h except
 * gpTranimitGPDF (gp_stub.c). The table g_gpDataIndSecReqTab and the entry
 * helpers are defined in gp_stub.c. */
#include "zbi.h"
#include "ev_timer.h"
#include "gp_base.h"

#if ZB_ROUTER_ROLE

#define GP_CHANNEL_BASE                11 /* channel numbers are offsets from this */
#define GP_TRANSMIT_CHANNEL_MS         5000
#define GP_KEY_LEN                     CCM_KEY_SIZE
#define GP_KEY_TYPE_NWK                1
#define GP_KEY_TYPE_DERIVED_INDIVIDUAL 7
#define GP_KEY_TYPE_OUT_OF_THE_BOX     4
#define GP_KEY_TYPE_LAST_VALID         7
#define GP_ALIAS_MIN                   0x0001
#define GP_ALIAS_MAX                   0xFFF6
#define GP_ALIAS_DEFAULT               0x0007

/* Device_annce of the alias (gp.md 6). */
#define GP_ANNCE_NWK_RADIUS 0x1E
#define GP_ANNCE_BROADCAST  0xFFFD
#define GP_ANNCE_CLUSTER    0x0013
#define GP_ANNCE_PROFILE    0x0000
#define GP_ANNCE_LEN        (8 + 8 + 12) /* NWK header, APS header, ZDP payload */
#define GP_ANNCE_HANDLE     0xFF         /* not a GP handle: NWK releases the confirm */
#define GP_NWK_FC_DATA_V2   0x0008       /* data frame, protocol version 2 */

/* The temporary channel period (gp.md 7, 9). Module-owned, so that it cannot
 * fail to start. */
static ev_timer_event_t gpChannelEvt;

gp_base_t g_gpBaseCtx = {NULL, 0, 2};

/* Restores the operational channel (channel numbers 11 to 26). */
static void gpChannelRestore(void)
{
	tl_zbMacChannelSet(g_gpBaseCtx.gpOperationalChannel);
}

/* End of the temporary channel period: back to the operational channel and
 * the queued maintenance frame goes (gp.md 7). */
static int gpTransmitChannelExpire(void *data)
{
	(void)data;
	gpChannelRestore();
	gpTxQueueMaintenceClear();
	return -1;
}

static bool gpKeyNonZero(const u8 *k)
{
	u8 i;

	for (i = 0; i < GP_KEY_LEN; i++) {
		if (k[i] != 0) {
			return TRUE;
		}
	}
	return FALSE;
}

/* The SrcID, or the IEEE address for application id 2, compared as gpdId_t. */
static bool gpdIdSame(u8 appId, gpdId_t a, gpdId_t b)
{
	if (appId == GP_APP_ID_GPD) {
		return memcmp(a.gpdIeeeAddr, b.gpdIeeeAddr, sizeof(addrExt_t)) == 0;
	}
	return a.srcId == b.srcId;
}

/* Open GP cluster attributes used for key recovery (gp.md 7). Defined by the
 * open SDK's GP cluster, not in this repository. */
extern u8 zclGpAttr_gpSharedSecKey[GP_KEY_LEN];
extern u8 zclGpAttr_gpSharedSecKeyType;

void gpSwitchToTransmitChannel(u8 operationChannel, u8 tempMasterTxChannel)
{
	g_gpBaseCtx.gpOperationalChannel = (u8)(operationChannel + GP_CHANNEL_BASE);
	g_gpBaseCtx.transmitChannelTimeoutEvt = &gpChannelEvt;
	/* A new call restarts the period. */
	ev_unon_timer(&gpChannelEvt);
	gpChannelEvt.cb = gpTransmitChannelExpire;
	gpChannelEvt.data = NULL;
	tl_zbMacChannelSet((u8)(tempMasterTxChannel + GP_CHANNEL_BASE));
	ev_on_timer(&gpChannelEvt, GP_TRANSMIT_CHANNEL_MS);
}

void gpTransmitChannelTimeoutStop(void)
{
	if (g_gpBaseCtx.transmitChannelTimeoutEvt == NULL ||
	    !ev_timer_exist(g_gpBaseCtx.transmitChannelTimeoutEvt)) {
		return;
	}
	ev_unon_timer(g_gpBaseCtx.transmitChannelTimeoutEvt);
	gpChannelRestore();
}

u16 gpAliasSrcAddrDerived(u8 appId, gpdId_t gpdId)
{
	u16 low, high, x;

	if (appId != GP_APP_ID_SRC_ID && appId != GP_APP_ID_GPD) {
		return GP_ALIAS_DEFAULT;
	}
	/* For application id 2 the first four octets of the IEEE address. */
	low = (u16)(gpdId.srcId & 0xFFFF);
	high = (u16)(gpdId.srcId >> 16);
	if (low >= GP_ALIAS_MIN && low <= GP_ALIAS_MAX) {
		return low;
	}
	x = (u16)(low ^ high);
	if (x >= GP_ALIAS_MIN && x <= GP_ALIAS_MAX) {
		return x;
	}
	return (low == 0) ? GP_ALIAS_DEFAULT : (u16)(low - 8);
}

u8 gppTunnelingDelayGet(bool rxAfterTx, u8 lqi, bool firstToForward, bool noRoute)
{
	u8 d = rxAfterTx ? 32 : 5;

	if (noRoute) {
		return (u8)(d + 100);
	}
	if (!firstToForward) {
		return (u8)(d + ((lqi != 0) ? 32 : 96));
	}
	return d;
}

/* Broadcasts a Device_annce with the alias as NWK source and short address,
 * IEEE address all 0xFF and capability 0 (gp.md 6). The frame is built here:
 * data frame, APS unicast to ZDO, ZDP sequence number and APS counter 0. */
void gpDevAnnceAliasSend(u16 aliasNwkAddr)
{
	zb_buf_t *buf;
	zb_mscp_data_req_t req;
	u16 off = (u16)(ZB_BUF_SIZE - 2 - GP_ANNCE_LEN);
	u8 *p;

	buf = zb_buf_allocate();
	if (buf == NULL) {
		return;
	}
	p = buf->buf + off;
	/* NWK header: frame control, destination, source, radius, sequence. */
	p = zbi_put16(p, GP_NWK_FC_DATA_V2);
	p = zbi_put16(p, GP_ANNCE_BROADCAST);
	p = zbi_put16(p, aliasNwkAddr);
	*p++ = GP_ANNCE_NWK_RADIUS;
	*p++ = 0;
	/* APS header: frame control, destination endpoint, cluster, profile,
	 * source endpoint, counter. */
	*p++ = 0;
	*p++ = 0;
	p = zbi_put16(p, GP_ANNCE_CLUSTER);
	p = zbi_put16(p, GP_ANNCE_PROFILE);
	*p++ = 0;
	*p++ = 0;
	/* ZDP payload: sequence number, NWK address, IEEE address, capability. */
	*p++ = 0;
	p = zbi_put16(p, aliasNwkAddr);
	memset(p, 0xFF, sizeof(addrExt_t));
	p += sizeof(addrExt_t);
	*p++ = 0;

	memset(&req, 0, sizeof req);
	req.dstPanId = NIB_PAN_ID();
	req.srcAddr.addrMode = ZB_ADDR_16BIT_DEV_OR_BROADCAST;
	req.dstAddr.addrMode = ZB_ADDR_16BIT_DEV_OR_BROADCAST;
	req.dstAddr.addr.shortAddr = MAC_SHORT_ADDR_BROADCAST;
	req.msduLength = GP_ANNCE_LEN;
	req.msduHandle = GP_ANNCE_HANDLE;
	req.msdu = buf->buf + off;
	req.txOptions = 0;
	memcpy(buf->buf, &req, sizeof req);
	tl_zbMacMcpsDataRequest(buf);
}

bool gpSecKeyTypeMappingChk(u8 secKeyTypeInProxy, u8 secKeyTypeFromGPDF)
{
	bool keyBit = secKeyTypeFromGPDF != 0;

	/* Reserved types and out-of-range values fit no key bit. */
	if (secKeyTypeInProxy > GP_KEY_TYPE_LAST_VALID || secKeyTypeInProxy == 5 ||
	    secKeyTypeInProxy == 6) {
		return TRUE;
	}
	if (keyBit) {
		return secKeyTypeInProxy <= 3;
	}
	return secKeyTypeInProxy == GP_KEY_TYPE_OUT_OF_THE_BOX ||
	       secKeyTypeInProxy == GP_KEY_TYPE_DERIVED_INDIVIDUAL;
}

gpSecRsp_status_t gpKeyRecovery(u8 gpdfKeyType, u8 entryKeyType, u8 *entryKey,
				gpSecRsp_status_t status, u8 *pKeyType, u8 *pKey)
{
	bool keyBit = (gpdfKeyType & 0x01) != 0;

	if (keyBit) {
		/* Individual key only. */
		if ((entryKeyType != GP_KEY_TYPE_OUT_OF_THE_BOX &&
		     entryKeyType != GP_KEY_TYPE_DERIVED_INDIVIDUAL) ||
		    !gpKeyNonZero(entryKey)) {
			return GP_SEC_RSP_STATUS_DROP_FRAME;
		}
		*pKeyType = entryKeyType;
		memcpy(pKey, entryKey, GP_KEY_LEN);
		return status;
	}
	if (entryKeyType == GP_KEY_TYPE_NWK) {
		if (gpKeyNonZero(entryKey)) {
			*pKeyType = GP_KEY_TYPE_NWK;
			memcpy(pKey, entryKey, GP_KEY_LEN);
			return status;
		}
		if (zclGpAttr_gpSharedSecKeyType == GP_KEY_TYPE_NWK &&
		    gpKeyNonZero(zclGpAttr_gpSharedSecKey)) {
			*pKeyType = GP_KEY_TYPE_NWK;
			memcpy(pKey, zclGpAttr_gpSharedSecKey, GP_KEY_LEN);
			return status;
		}
		if (gpKeyNonZero(ss_ib.nwkSecurMaterialSet[ss_ib.activeSecureMaterialIndex].key)) {
			*pKeyType = GP_KEY_TYPE_NWK;
			memcpy(pKey, ss_ib.nwkSecurMaterialSet[ss_ib.activeSecureMaterialIndex].key,
			       GP_KEY_LEN);
			return status;
		}
		return GP_SEC_RSP_STATUS_DROP_FRAME;
	}
	if (entryKeyType == 2 || entryKeyType == 3) {
		if (gpKeyNonZero(entryKey)) {
			*pKeyType = entryKeyType;
			memcpy(pKey, entryKey, GP_KEY_LEN);
			return status;
		}
		if (zclGpAttr_gpSharedSecKeyType == entryKeyType &&
		    gpKeyNonZero(zclGpAttr_gpSharedSecKey)) {
			*pKeyType = entryKeyType;
			memcpy(pKey, zclGpAttr_gpSharedSecKey, GP_KEY_LEN);
			return status;
		}
	}
	return GP_SEC_RSP_STATUS_DROP_FRAME;
}

bool gpDataIndDuplicateFind(u8 appId, gpdId_t gpdId, u32 secFrameCounter, u8 handle)
{
	u8 i;
	gp_data_ind_entry_t *e;

	for (i = 0; i < GP_DATA_IND_SEC_REQ_TAB_NUM; i++) {
		e = &g_gpDataIndSecReqTab[i];
		if (e->used && e->dGpStubHandle != handle && e->appId == appId &&
		    e->frameCounter == secFrameCounter && gpdIdSame(appId, e->gpdId, gpdId)) {
			return TRUE;
		}
	}
	return FALSE;
}

/* Frames received through a proxy. A repeat of a tunnelled frame is found as
 * a duplicate even though its entry has the same handle (gp.md 6). */
bool gpDataTunneledDuplicateCheck(u8 appId, gpdId_t gpdId, u32 secFrameCounter)
{
	u8 i;
	gp_data_ind_entry_t *e;

	for (i = 0; i < GP_DATA_IND_SEC_REQ_TAB_NUM; i++) {
		e = &g_gpDataIndSecReqTab[i];
		if (e->used && e->appId == appId && e->frameCounter == secFrameCounter &&
		    gpdIdSame(appId, e->gpdId, gpdId)) {
			return TRUE;
		}
	}
	e = gpDataIndEntryFreeGet();
	if (e == NULL) {
		return TRUE;
	}
	if (g_gpBaseCtx.gpDuplicateTimeout == 0) {
		return FALSE;
	}
	e->buf = NULL;
	e->frameCounter = secFrameCounter;
	e->gpdId = gpdId;
	e->timeout = g_gpBaseCtx.gpDuplicateTimeout;
	e->dGpStubHandle = GP_HANDLE_TUNNELED_GPD_CMD;
	e->appId = appId;
	e->gpdfSecKey = 0;
	e->gpdfSecLevel = 0;
	e->reserved = 1;
	e->used = 1;
	return FALSE;
}

#endif /* ZB_ROUTER_ROLE */
