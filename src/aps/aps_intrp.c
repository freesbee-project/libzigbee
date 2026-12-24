/* SPDX-License-Identifier: Apache-2.0 */
/* APS inter-PAN (aps.md 9, 11.4, Annex G): the compact frame for sending and
 * the indication of a received inter-PAN frame. Who defines what: see
 * aps_int.h.
 *
 * Layout of a request buffer: the NLDE request at the start, the two octets of
 * the NWK stub header at INTRP_STUB_OFF, the APS frame behind them. The NWK
 * request writes the stub and takes ownership of the buffer. */
#include "aps_int.h"
#include "nwk.h"
#include "nwk_nib.h"
#include "zb_af.h"
#include "zb_task_queue.h"
#include "tl_zb_mac.h"

#define INTRP_STUB_OFF    96
#define INTRP_RX_OFF      ((sizeof(aps_data_ind_t) + 3u) & ~3u)
#define INTRP_EP_MAX      240
#define INTRP_HDR_UNICAST 5 /* frame control, cluster, profile */
#define INTRP_HDR_GROUP   7 /* frame control, group, cluster, profile */

/* The request and the stub must fit before the frame. */
typedef char apsIntrpRoom[(INTRP_STUB_OFF >= sizeof(zb_mscp_data_req_t)) ? 1 : -1];
typedef char apsIntrpReq[(INTRP_STUB_OFF >= sizeof(aps_data_req_t)) ? 1 : -1];

/* PAN identifier of the last inter-PAN sender, for a reply to that PAN
 * (aps.md 9). No header names the accessor; see the report. */
u16 aps_interPanPeerPanId;

/* What the confirm of a sent frame needs. NWK reports only the handle. */
#define INTRP_PENDING 4

/* A slot is busy while status is set. */
static apsdeDataConf_t intrpPending[INTRP_PENDING];

/* The oldest slot is reused when all are busy. */
static u8 intrpNext;

static void intrpRemember(const aps_data_req_t *req)
{
	u8 i = intrpNext;

	intrpNext = (u8)((intrpNext + 1) % INTRP_PENDING);
	aps_cnfFill(&intrpPending[i], req);
	intrpPending[i].status = TRUE;
	intrpPending[i].dstEndpoint = req->aps_addr.dst_endpoint;
}

bool aps_interPanConfirm(u8 handle, u8 status)
{
	u8 i;

	for (i = 0; i < INTRP_PENDING; i++) {
		if (intrpPending[i].status && intrpPending[i].handle == handle) {
			intrpPending[i].status = FALSE;
			aps_confirm(&intrpPending[i], status);
			return TRUE;
		}
	}
	return FALSE;
}

/* A request that could not be sent: its confirm goes out at once. */
static void intrpFail(zb_buf_t *buf, const aps_data_req_t *req, u8 status)
{
	apsdeDataConf_t cnf;

	zb_buf_free(buf);
	if (req->handle >= 0x40) {
		return; /* internal handles are not confirmed to AF */
	}
	aps_cnfFill(&cnf, req);
	cnf.dstEndpoint = req->aps_addr.dst_endpoint;
	aps_confirm(&cnf, status);
}

void aps_interPanSend(zb_buf_t *buf)
{
	aps_data_req_t req;
	nlde_data_req_t nr;
	aps_hdr_t h;
	u8 hl, *nsdu;
	u8 len;
	bool group;

	memcpy(&req, buf->buf, sizeof req);
	if (req.asdu == NULL || req.asdu < buf->buf ||
	    (u16)(req.asdu - buf->buf) + req.asdu_length > ZB_BUF_SIZE) {
		intrpFail(buf, &req, APS_STATUS_INVALID_PARAMETER);
		return;
	}
	/* Binding (0x00 and others) has no inter-PAN form. */
	if (req.dst_addr_mode != APS_SHORT_GROUPADDR_NOEP &&
	    req.dst_addr_mode != APS_SHORT_DSTADDR_WITHEP &&
	    req.dst_addr_mode != APS_LONG_DSTADDR_WITHEP) {
		intrpFail(buf, &req, APS_STATUS_INVALID_PARAMETER);
		return;
	}
	group = req.dst_addr_mode == APS_SHORT_GROUPADDR_NOEP;
	hl = group ? INTRP_HDR_GROUP : INTRP_HDR_UNICAST;
	len = req.asdu_length;
	if ((u16)INTRP_STUB_OFF + 2 + hl + len > ZB_BUF_SIZE) {
		intrpFail(buf, &req, APS_STATUS_ASDU_TOO_LONG);
		return;
	}

	/* The ASDU may lie anywhere in the buffer: move it first, then write the
	 * header in front of it. */
	nsdu = buf->buf + INTRP_STUB_OFF + 2;
	memmove(nsdu + hl, req.asdu, len);
	memset(&h, 0, sizeof h);
	h.fc = (u8)(APS_FC_INTERPAN | ((group ? APS_DELIVERY_GROUP : APS_DELIVERY_UNICAST) << 2));
	h.group = req.aps_addr.dst_group_addr;
	h.cluster = req.cluster_id;
	h.profile = req.profile_id;
	(void)aps_hdrBuild(nsdu, &h);

	memset(&nr, 0, sizeof nr);
	nr.nsdu = nsdu;
	nr.nsduLen = (u8)(hl + len);
	nr.ndsuHandle = req.handle;
	nr.discoverRoute = 0;
	if (req.dst_addr_mode == APS_LONG_DSTADDR_WITHEP) {
		nr.addrMode = ZB_ADDR_64BIT_DEV;
		memcpy(nr.ieeAddr, req.aps_addr.dst_ext_addr, EXT_ADDR_LEN);
		nr.dstAddr = 0xFFFF;
	} else {
		nr.addrMode = ZB_ADDR_16BIT_DEV_OR_BROADCAST;
		nr.dstAddr = group ? req.aps_addr.dst_group_addr : req.aps_addr.dst_short_addr;
	}
	memcpy(buf->buf, &nr, sizeof nr);
	if (req.handle < 0x40) {
		intrpRemember(&req);
	}
	nwk_interPanDataReq(buf, 0xFFFF);
}

void aps_interPanDataIndCb(void *p)
{
	zb_buf_t *buf = (zb_buf_t *)p;
	zb_mscp_data_ind_t mi;
	aps_data_ind_t ind;
	const u8 *f;
	u8 n, hl, ep = 0;
	u8 type, delivery;
	u16 off, aplen, group = 0, cluster, profile, payloadLen;
	bool isGroup;

	memcpy(&mi, buf->buf, sizeof mi);
	if (mi.msdu == NULL || mi.msdu < buf->buf) {
		zb_buf_free(buf);
		return;
	}
	off = (u16)(mi.msdu - buf->buf);
	n = mi.msduLength;
	if (off + n > ZB_BUF_SIZE || n <= 2) {
		zb_buf_free(buf);
		return;
	}
	/* The first two octets are the NWK stub; APS starts behind them. */
	f = mi.msdu + 2;
	aplen = (u16)(n - 2);
	type = (u8)APS_FC_TYPE(f[0]);
	delivery = (u8)APS_FC_DELIVERY(f[0]);
	if (type != APS_FC_INTERPAN || delivery == 1) {
		zb_buf_free(buf);
		return;
	}
	isGroup = delivery == APS_DELIVERY_GROUP;
	hl = isGroup ? INTRP_HDR_GROUP : INTRP_HDR_UNICAST;
	if (aplen < hl) {
		zb_buf_free(buf);
		return;
	}
	if (isGroup) {
		group = zbi_get16(f + 1);
		cluster = zbi_get16(f + 3);
		profile = zbi_get16(f + 5);
	} else {
		cluster = zbi_get16(f + 1);
		profile = zbi_get16(f + 3);
	}
	payloadLen = (u16)(aplen - hl);
	if (INTRP_RX_OFF + payloadLen > ZB_BUF_SIZE) {
		zb_buf_free(buf);
		return;
	}

	/* The first registered endpoint whose simple descriptor lists the cluster
	 * as input or output. */
	for (ep = 1; ep <= INTRP_EP_MAX; ep++) {
		af_simple_descriptor_t *sd = af_simpleDescGet(ep);

		if (sd != NULL && af_clsuterIdMatched(cluster, sd)) {
			break;
		}
	}
	if (ep > INTRP_EP_MAX) {
		zb_buf_free(buf);
		return;
	}

	aps_interPanPeerPanId = mi.srcPanId;

	/* The ASDU moves behind the indication; the source may overlap it. */
	memmove(buf->buf + INTRP_RX_OFF, f + hl, payloadLen);

	memset(&ind, 0, sizeof ind);
	if (isGroup) {
		ind.dst_addr_mode = APS_SHORT_GROUPADDR_NOEP;
		ind.dst_addr = group;
	} else {
		ind.dst_addr_mode = APS_SHORT_DSTADDR_WITHEP;
		ind.dst_addr = NIB_NETWORK_ADDRESS();
	}
	ind.dst_ep = ep;
	if (mi.srcAddr.addrMode == ZB_ADDR_64BIT_DEV) {
		ind.src_addr_mode = APS_LONG_SRCADDR_WITHEP;
		memcpy(ind.src_ext_addr, mi.srcAddr.addr.extAddr, EXT_ADDR_LEN);
		ind.srcMacAddr = ZBI_ADDR_NONE;
	} else {
		ind.src_addr_mode = APS_SHORT_SRCADDR_WITHEP;
		ind.src_short_addr = mi.srcAddr.addr.shortAddr;
		ind.srcMacAddr = mi.srcAddr.addr.shortAddr;
	}
	ind.profile_id = profile;
	ind.cluster_id = cluster;
	ind.asduLength = payloadLen;
	ind.asdu = buf->buf + INTRP_RX_OFF;
	ind.rx_tick = mi.timestamp;
	ind.lqi = mi.mpduLinkQuality;
	ind.status = 0;
	memcpy(buf->buf, &ind, sizeof ind);
	tl_zbTaskPost(af_aps_data_entry, buf);
}
