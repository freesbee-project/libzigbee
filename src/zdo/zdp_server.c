/* SPDX-License-Identifier: Apache-2.0 */
/* ZDP server (zdo.md 6.1 to 6.8, 6.6): address, descriptor, active endpoint,
 * match descriptor, system server discovery, bind and unbind requests, and
 * End_Device_Bind (served by the coordinator). Who defines what: zdo_int.h.
 *
 * Every Indicate function gets a packet buffer that holds an aps_data_ind_t
 * with the ASDU starting at the TSN; it frees the buffer on every path, or
 * hands it to a timer that does. Responses are copied by AF, so they need no
 * packet buffer. */
#include "zdo_int.h"
#include "zb_af.h"
#include "aps_api.h"
#include "nwk.h"
#include "nwk_nib.h"
#include "nwk_neighbor.h"
#include "nwk_addr_map.h"
#include "ev_timer.h"
#include "zb_buffer.h"

#define ZDP_RSP_MAX         ZDO_CMD_PAYLOAD_MAX
/* Address requests are answered 200 ms after reception (zdo.md 6.2). */
#define ZDP_ADDR_WAIT_MS    200
/* End_Device_Bind: wait for the partner, and between the steps (zdo.md 6.8). */
#define ZDP_EDB_WAIT_MS     20000
#define ZDP_CHILD_MAX       15
#define ZDP_EP_MAX          240
/* Green Power endpoint: accepted by router-class devices only. */
#define ZDP_EP_GP           242
#define ZDP_ACTIVE_EP_MAX   MAX_ACTIVE_EP_NUMBER
#define ZDP_MATCH_MAX       16
#define ZDP_EDB_CLUSTER_MAX 16

#define ZDP_ADDR_LEN 8

/* Fixed sizes of the request fields used here, with the TSN. */
#define ZDP_NWK_REQ_LEN     11 /* TSN, IEEE (8), type, start index */
#define ZDP_IEEE_REQ_LEN    5  /* TSN, NWK (2), type, start index */
#define ZDP_DESC_REQ_LEN    3  /* TSN, NWK (2) */
#define ZDP_SIMPLE_REQ_LEN  4
#define ZDP_MATCH_FIXED_LEN 6  /* TSN, NWK, profile, in count */
#define ZDP_BIND_FIXED_LEN  13 /* TSN, source IEEE, endpoint, cluster, mode */
#define ZDP_BIND_GROUP_LEN  15
#define ZDP_BIND_EXT_LEN    22

/* ---- common helpers ------------------------------------------------------ */

static u16 ownShort(void)
{
	return NIB_NETWORK_ADDRESS();
}

static bool isOwnIeee(const u8 *ext)
{
	return memcmp(ext, NIB_IEEE_ADDRESS(), sizeof(addrExt_t)) == 0;
}

static bool isBroadcastReq(const aps_data_ind_t *ind)
{
	return !ZBI_IS_UNICAST(ind->dst_addr);
}

/* Response to the requester: the request cluster with bit 15 set. */
static void rspSend(const aps_data_ind_t *ind, const u8 *pdu, u8 len)
{
	(void)zdp_frameSend(ind->src_short_addr, (u16)(ind->cluster_id | 0x8000), pdu, len);
}

#if ZB_ROUTER_ROLE
/* An end-device child of this device (zdo.md 6.2). */
static bool isEdChild(const tl_zb_normal_neighbor_entry_t *e)
{
	return e != NULL && e->deviceType == NWK_DEVICE_TYPE_ED &&
	       e->relationship == NEIGHBOR_IS_CHILD;
}

static u8 edChildCount(void)
{
	tl_zb_normal_neighbor_entry_t *e;
	u8 i, n = 0;

	for (i = 0; (e = tl_zbNeighborEntryGetFromIdx(i)) != NULL; i++) {
		if (isEdChild(e)) {
			n++;
		}
	}
	return n;
}

/* Short address of the k-th end-device child in table order. */
static u16 edChildAt(u8 k)
{
	tl_zb_normal_neighbor_entry_t *e;
	u8 i, n = 0;

	for (i = 0; (e = tl_zbNeighborEntryGetFromIdx(i)) != NULL; i++) {
		if (isEdChild(e)) {
			if (n == k) {
				return tl_zbshortAddrByIdx(e->addrmapIdx);
			}
			n++;
		}
	}
	return ZBI_ADDR_NONE;
}
#endif /* ZB_ROUTER_ROLE */

/* Whether addr is this device or one of its end-device children. */
static bool findByShort(u16 addr, addrExt_t ieee)
{
	if (addr == ownShort()) {
		memcpy(ieee, NIB_IEEE_ADDRESS(), sizeof(addrExt_t));
		return TRUE;
	}
#if ZB_ROUTER_ROLE
	{
		tl_zb_normal_neighbor_entry_t *e = nwk_neTblGetByShortAddr(addr);

		if (isEdChild(e)) {
			tl_zbExtAddrByIdx(e->addrmapIdx, ieee);
			return TRUE;
		}
	}
#endif
	return FALSE;
}

static bool findByExt(const u8 *ext, u16 *addr)
{
	addrExt_t key;

	memcpy(key, ext, sizeof(addrExt_t));
	if (isOwnIeee(key)) {
		*addr = ownShort();
		return TRUE;
	}
#if ZB_ROUTER_ROLE
	{
		tl_zb_normal_neighbor_entry_t *e = nwk_neTblGetByExtAddr(key);

		if (isEdChild(e)) {
			*addr = tl_zbshortAddrByIdx(e->addrmapIdx);
			return TRUE;
		}
	}
#endif
	return FALSE;
}

/* Status for an address of interest that is not this device (zdo.md 6.1).
 * descriptor: TRUE for node, power, simple and match requests. */
static u8 mismatchStatus(u16 addr, bool descriptor)
{
#if ZB_ROUTER_ROLE
	if (descriptor && isEdChild(nwk_neTblGetByShortAddr(addr))) {
		return ZDO_NO_DESCRIPTOR;
	}
	(void)addr;
	return ZDO_DEVICE_NOT_FOUND;
#else
	(void)addr;
	(void)descriptor;
	return ZDO_INVALID_REQUEST;
#endif
}

/* Application endpoints 1..240 that are registered, ascending, at most max. */
static u8 appEndpoints(u8 *list, u8 max)
{
	u16 ep;
	u8 n = 0;

	for (ep = 1; ep <= ZDP_EP_MAX && n < max; ep++) {
		if (af_simpleDescGet((u8)ep) != NULL) {
			list[n++] = (u8)ep;
		}
	}
	return n;
}

static bool listHas(const u16 *lst, u8 n, u16 cluster)
{
	u8 i;

	if (lst == NULL) {
		return FALSE;
	}
	for (i = 0; i < n; i++) {
		if (lst[i] == cluster) {
			return TRUE;
		}
	}
	return FALSE;
}

/* ---- NWK_addr_req and IEEE_addr_req (zdo.md 6.2) ------------------------- */

/* Processing 200 ms after reception; buf is freed here. */
static void addrReqProcess(zb_buf_t *b)
{
	aps_data_ind_t *ind = (aps_data_ind_t *)b->buf;
	const u8 *a = ind->asdu;
	bool isNwk = ind->cluster_id == NWK_ADDR_REQ_CLID;
	bool bcast = isBroadcastReq(ind);
	addrExt_t reqIeee;
	addrExt_t devIeee;
	addrExt_t pairIeee;
	u16 reqNwk = 0;
	u16 devNwk = 0;
	u16 pairNwk;
	u8 type, start, status, n;
	bool found;
	u8 pdu[ZDP_RSP_MAX];

	memset(reqIeee, 0, sizeof reqIeee);
	memset(devIeee, 0, sizeof devIeee);
	if (isNwk) {
		memcpy(reqIeee, a + 1, sizeof(addrExt_t));
		type = a[9];
		start = a[10];
		found = findByExt(reqIeee, &devNwk);
		memcpy(devIeee, reqIeee, sizeof(addrExt_t));
	} else {
		reqNwk = zbi_get16(a + 1);
		type = a[3];
		start = a[4];
		found = findByShort(reqNwk, devIeee);
		devNwk = reqNwk;
	}

	if (!found) {
		status = ZDO_DEVICE_NOT_FOUND;
	} else if (type > 1) {
		status = ZDO_INVALID_REQUEST;
	} else {
		status = ZDO_SUCCESS;
	}
	/* Only SUCCESS is answered to a broadcast request. */
	if (bcast && status != ZDO_SUCCESS) {
		return;
	}

	/* The address pair of the response (zdo.md 6.2 table). */
	if (status == ZDO_SUCCESS) {
		if (type == 0) {
			memcpy(pairIeee, devIeee, sizeof(addrExt_t));
			pairNwk = devNwk;
		} else {
			memcpy(pairIeee, NIB_IEEE_ADDRESS(), sizeof(addrExt_t));
			pairNwk = ownShort();
		}
	} else if (status == ZDO_DEVICE_NOT_FOUND) {
		if (isNwk) {
			memcpy(pairIeee, reqIeee, sizeof(addrExt_t));
			pairNwk = ZBI_ADDR_NONE;
		} else {
			memset(pairIeee, 0xff, sizeof(addrExt_t));
			pairNwk = reqNwk;
		}
	} else {
		if (isNwk) {
			memcpy(pairIeee, reqIeee, sizeof(addrExt_t));
			pairNwk = devNwk;
		} else {
			memcpy(pairIeee, NIB_IEEE_ADDRESS(), sizeof(addrExt_t));
			pairNwk = ownShort();
		}
	}

	pdu[0] = a[0];
	pdu[1] = status;
	memcpy(pdu + 2, pairIeee, sizeof(addrExt_t));
	(void)zbi_put16(pdu + 10, pairNwk);
	n = 12;

#if ZB_ROUTER_ROLE
	/* Child list: type 1 on a successful answer. An end device gives no list. */
	if (status == ZDO_SUCCESS && type == 1) {
		u8 total = edChildCount();
		u8 cnt, k;

		if (total == 0) {
			pdu[n++] = 0;
		} else if (start >= total) {
			pdu[n++] = 0;
			pdu[n++] = start;
		} else {
			cnt = (u8)(total - start);
			if (cnt > ZDP_CHILD_MAX) {
				cnt = ZDP_CHILD_MAX;
			}
			pdu[n++] = cnt;
			pdu[n++] = start;
			for (k = 0; k < cnt; k++) {
				(void)zbi_put16(pdu + n, edChildAt((u8)(start + k)));
				n += 2;
			}
		}
	}
#endif
	rspSend(ind, pdu, n);
}

static int addrReqRun(void *arg)
{
	zb_buf_t *b = (zb_buf_t *)arg;

	addrReqProcess(b);
	(void)zb_buf_free(b);
	return -1;
}

void zdo_nwkAddrIndicate(void *buf)
{
	zb_buf_t *b = (zb_buf_t *)buf;
	aps_data_ind_t *ind = (aps_data_ind_t *)b->buf;

	if (ind->asduLength < ZDP_NWK_REQ_LEN || ind->asdu == NULL) {
		(void)zb_buf_free(b);
		return;
	}
	/* A lost timer only means no answer; the requester asks again. */
	if (ev_timer_taskPost(addrReqRun, b, ZDP_ADDR_WAIT_MS) == NULL) {
		(void)zb_buf_free(b);
	}
}

void zdo_ieeeAddrIndicate(void *buf)
{
	zb_buf_t *b = (zb_buf_t *)buf;
	aps_data_ind_t *ind = (aps_data_ind_t *)b->buf;

	if (ind->asduLength < ZDP_IEEE_REQ_LEN || ind->asdu == NULL) {
		(void)zb_buf_free(b);
		return;
	}
	if (ev_timer_taskPost(addrReqRun, b, ZDP_ADDR_WAIT_MS) == NULL) {
		(void)zb_buf_free(b);
	}
}

/* ---- Node_Desc, Power_Desc, Simple_Desc (zdo.md 6.3) --------------------- */

/* Simple descriptor (zdo.md 6.3 and the SDK layout): the bytes after the
 * length octet. Returns the number of octets written. */
/* The 13 octets of the node descriptor (R22 2.3.2.3). */
static u8 nodeDescEncode(u8 *p, const node_descriptor_t *nd)
{
	p[0] = (u8)(nd->logical_type | (nd->complex_descriptor_ava << 3) |
		    (nd->user_descriptor_ava << 4) | (nd->reserved << 5));
	p[1] = (u8)(nd->aps_flag | (nd->freq_band << 3));
	p[2] = nd->mac_capability_flag;
	p[3] = nd->mcL8;
	p[4] = nd->mcH8;
	p[5] = nd->max_buff_size;
	(void)zbi_put16(p + 6, nd->max_in_tr_size);
	(void)zbi_put16(p + 8, nd->server_mask);
	(void)zbi_put16(p + 10, nd->max_out_tr_size);
	p[12] = nd->desc_capability_field;
	return 13;
}

static u8 simpleDescEncode(u8 *p, const af_simple_descriptor_t *sd)
{
	u8 *q = p;
	u8 i;

	*q++ = sd->endpoint;
	q = zbi_put16(q, sd->app_profile_id);
	q = zbi_put16(q, sd->app_dev_id);
	*q++ = (u8)(sd->app_dev_ver & 0x0f);
	*q++ = sd->app_in_cluster_count;
	for (i = 0; i < sd->app_in_cluster_count; i++) {
		q = zbi_put16(q, sd->app_in_cluster_lst[i]);
	}
	*q++ = sd->app_out_cluster_count;
	for (i = 0; i < sd->app_out_cluster_count; i++) {
		q = zbi_put16(q, sd->app_out_cluster_lst[i]);
	}
	return (u8)(q - p);
}

/* Endpoint check of the simple descriptor request (zdo.md 6.3). */
static bool simpleEpAccepted(u8 ep)
{
	if (ep == 0) {
		return FALSE;
	}
	if (ep <= ZDP_EP_MAX) {
		return TRUE;
	}
#if ZB_ROUTER_ROLE
	return ep == ZDP_EP_GP;
#else
	return FALSE;
#endif
}

void zdo_descriptorsIndicate(void *buf)
{
	zb_buf_t *b = (zb_buf_t *)buf;
	aps_data_ind_t *ind = (aps_data_ind_t *)b->buf;
	const u8 *a = ind->asdu;
	u16 addr;
	u8 pdu[ZDP_RSP_MAX];
	u8 n = 4; /* TSN, status, address */
	u8 status = ZDO_SUCCESS;

	if (isBroadcastReq(ind) || a == NULL) {
		(void)zb_buf_free(b);
		return;
	}
	if (ind->cluster_id == SIMPLE_DESC_REQ_CLID) {
		if (ind->asduLength < ZDP_SIMPLE_REQ_LEN) {
			(void)zb_buf_free(b);
			return;
		}
	} else if (ind->asduLength < ZDP_DESC_REQ_LEN) {
		(void)zb_buf_free(b);
		return;
	}

	addr = zbi_get16(a + 1);
	pdu[0] = a[0];
	if (addr != ownShort()) {
		pdu[1] = mismatchStatus(addr, TRUE);
		(void)zbi_put16(pdu + 2, addr);
		if (ind->cluster_id == SIMPLE_DESC_REQ_CLID) {
			pdu[n++] = 0; /* length 0 on any error */
		}
		rspSend(ind, pdu, n);
		(void)zb_buf_free(b);
		return;
	}

	if (ind->cluster_id == NODE_DESC_REQ_CLID) {
		node_descriptor_t nd;

		af_nodeDescriptorCopy(&nd);
		n = (u8)(n + nodeDescEncode(pdu + n, &nd));
	} else if (ind->cluster_id == POWER_DESC_REQ_CLID) {
		power_descriptor_t pd;

		af_powerDescriptorCopy(&pd);
		pdu[n++] = (u8)(pd.current_power_mode | (pd.available_power_sources << 4));
		pdu[n++] = (u8)(pd.current_power_source | (pd.current_power_source_level << 4));
	} else {
		u8 ep = a[3];
		const af_simple_descriptor_t *sd = NULL;
		u8 size = 0;

		if (!simpleEpAccepted(ep)) {
			status = ZDO_INVALID_EP;
		} else {
			sd = af_simpleDescGet(ep);
			if (sd == NULL) {
				status = ZDO_NOT_ACTIVE;
			} else {
				size = (u8)(8 + 2 * (sd->app_in_cluster_count +
						     sd->app_out_cluster_count));
				if (4 + 1 + size > ZDP_RSP_MAX) {
					status = ZDO_INSUFFICIENT_SPACE;
				}
			}
		}
		if (status == ZDO_SUCCESS) {
			pdu[n++] = size;
			n = (u8)(n + simpleDescEncode(pdu + n, sd));
		} else {
			pdu[n++] = 0;
		}
	}
	pdu[1] = status;
	(void)zbi_put16(pdu + 2, addr);
	rspSend(ind, pdu, n);
	(void)zb_buf_free(b);
}

/* ---- Active_EP_req (zdo.md 6.4) ------------------------------------------ */

void zdo_activeEpIndicate(void *buf)
{
	zb_buf_t *b = (zb_buf_t *)buf;
	aps_data_ind_t *ind = (aps_data_ind_t *)b->buf;
	const u8 *a = ind->asdu;
	u16 addr;
	u8 pdu[ZDP_RSP_MAX];
	u8 list[ZDP_ACTIVE_EP_MAX];
	u8 cnt = 0;
	u8 n = 4;

	if (isBroadcastReq(ind) || a == NULL || ind->asduLength < ZDP_DESC_REQ_LEN) {
		(void)zb_buf_free(b);
		return;
	}
	addr = zbi_get16(a + 1);
	pdu[0] = a[0];
	if (addr == ownShort()) {
		pdu[1] = ZDO_SUCCESS;
		cnt = appEndpoints(list, ZDP_ACTIVE_EP_MAX);
	} else {
		pdu[1] = mismatchStatus(addr, FALSE);
	}
	(void)zbi_put16(pdu + 2, addr);
	pdu[n++] = cnt;
	memcpy(pdu + n, list, cnt);
	n = (u8)(n + cnt);
	rspSend(ind, pdu, n);
	(void)zb_buf_free(b);
}

/* ---- Match_Desc_req (zdo.md 6.5) ----------------------------------------- */

void zdo_matchDescriptorIndicate(void *buf)
{
	zb_buf_t *b = (zb_buf_t *)buf;
	aps_data_ind_t *ind = (aps_data_ind_t *)b->buf;
	const u8 *a = ind->asdu;
	bool bcast = isBroadcastReq(ind);
	u16 addr, profile;
	u8 nIn, nOut;
	u16 reqIn[ZDP_MATCH_MAX];
	u16 reqOut[ZDP_MATCH_MAX];
	u8 i, ep, cnt = 0;
	u8 eps[ZDP_ACTIVE_EP_MAX];
	u8 pdu[ZDP_RSP_MAX];
	u8 n;
	u8 status;

	if (a == NULL || ind->asduLength < ZDP_MATCH_FIXED_LEN) {
		(void)zb_buf_free(b);
		return;
	}
	nIn = a[5];
	if (nIn > ZDP_MATCH_MAX || ind->asduLength < ZDP_MATCH_FIXED_LEN + 2 * nIn + 1) {
		(void)zb_buf_free(b);
		return;
	}
	nOut = a[6 + 2 * nIn];
	if ((u16)nIn + nOut > ZDP_MATCH_MAX ||
	    ind->asduLength < ZDP_MATCH_FIXED_LEN + 2 * ((u16)nIn + nOut) + 1) {
		(void)zb_buf_free(b);
		return;
	}
	for (i = 0; i < nIn; i++) {
		reqIn[i] = zbi_get16(a + 6 + 2 * i);
	}
	for (i = 0; i < nOut; i++) {
		reqOut[i] = zbi_get16(a + 7 + 2 * nIn + 2 * i);
	}

	addr = zbi_get16(a + 1);
	profile = zbi_get16(a + 3);
	pdu[0] = a[0];

	if (addr != ownShort() && ZBI_IS_UNICAST(addr)) {
		/* Address of interest is neither this device nor a broadcast. */
		status = mismatchStatus(addr, TRUE);
#if ZB_ROUTER_ROLE
		if (bcast && status == ZDO_NO_DESCRIPTOR) {
			(void)zb_buf_free(b);
			return;
		}
#else
		if (bcast) {
			(void)zb_buf_free(b);
			return;
		}
#endif
		pdu[1] = status;
		(void)zbi_put16(pdu + 2, addr);
		pdu[4] = 0;
		rspSend(ind, pdu, 5);
		(void)zb_buf_free(b);
		return;
	}

	for (ep = 1; ep <= ZDP_EP_MAX && cnt < ZDP_ACTIVE_EP_MAX; ep++) {
		const af_simple_descriptor_t *sd = af_simpleDescGet(ep);
		bool hit = FALSE;

		if (sd == NULL ||
		    (profile != WILDCARD_PROFILE_ID && sd->app_profile_id != profile)) {
			continue;
		}
		for (i = 0; i < nIn && !hit; i++) {
			hit = listHas(sd->app_in_cluster_lst, sd->app_in_cluster_count, reqIn[i]);
		}
		for (i = 0; i < nOut && !hit; i++) {
			hit = listHas(sd->app_out_cluster_lst, sd->app_out_cluster_count,
				      reqOut[i]);
		}
		if (hit) {
			eps[cnt++] = ep;
		}
	}

	if (cnt == 0 && bcast) {
		(void)zb_buf_free(b);
		return;
	}
	pdu[1] = ZDO_SUCCESS;
	(void)zbi_put16(pdu + 2, ownShort());
	pdu[4] = cnt;
	memcpy(pdu + 5, eps, cnt);
	n = (u8)(5 + cnt);
	rspSend(ind, pdu, n);
	(void)zb_buf_free(b);
}

/* ---- System_Server_Discovery_req (zdo.md 6.6) ---------------------------- */

void zdo_SysServerDiscoveryIndicate(void *buf)
{
	zb_buf_t *b = (zb_buf_t *)buf;
	aps_data_ind_t *ind = (aps_data_ind_t *)b->buf;
	const u8 *a = ind->asdu;
	node_descriptor_t nd;
	u16 mask, res;
	u8 pdu[4];

	if (a == NULL || ind->asduLength < 3) {
		(void)zb_buf_free(b);
		return;
	}
	mask = zbi_get16(a + 1);
	af_nodeDescriptorCopy(&nd);
	res = (u16)(nd.server_mask & mask);
	if (res != 0) {
		pdu[0] = a[0];
		pdu[1] = ZDO_SUCCESS;
		(void)zbi_put16(pdu + 2, res);
		rspSend(ind, pdu, 4);
	}
	(void)zb_buf_free(b);
}

/* ---- Bind_req and Unbind_req (zdo.md 6.7) -------------------------------- */

void zdo_bindOrUnbindIndicate(void *buf)
{
	zb_buf_t *b = (zb_buf_t *)buf;
	aps_data_ind_t *ind = (aps_data_ind_t *)b->buf;
	const u8 *a = ind->asdu;
	bool unbind = ind->cluster_id == UNBIND_REQ_CLID;
	u8 srcEp, mode, dstEp = 0;
	u16 group = 0;
	u8 status = ZDO_SUCCESS;
	u8 pdu[2];
	aps_me_bind_req_t req;
	aps_status_t st;

	if (isBroadcastReq(ind) || a == NULL || ind->asduLength < ZDP_BIND_FIXED_LEN) {
		(void)zb_buf_free(b);
		return;
	}
	srcEp = a[9];
	mode = a[12];
	if (mode == LONG_EXADDR_DSTENDPOINT) {
		if (ind->asduLength < ZDP_BIND_EXT_LEN) {
			(void)zb_buf_free(b);
			return;
		}
		dstEp = a[21];
	} else if (mode == SHORT_GROUPADDR_NODSTENDPOINT) {
		if (ind->asduLength < ZDP_BIND_GROUP_LEN) {
			(void)zb_buf_free(b);
			return;
		}
		group = zbi_get16(a + 13);
	}

	if (!isOwnIeee(a + 1)) {
		status = ZDO_NOT_SUPPORTED;
	} else if (srcEp == 0 || srcEp == 0xff) {
		status = ZDO_INVALID_EP;
	} else if (mode == LONG_EXADDR_DSTENDPOINT && dstEp == 0) {
		status = ZDO_INVALID_EP;
	} else if (mode != LONG_EXADDR_DSTENDPOINT && mode != SHORT_GROUPADDR_NODSTENDPOINT) {
		status = ZDO_INVALID_EP;
	}

	if (status == ZDO_SUCCESS) {
		memset(&req, 0, sizeof req);
		memcpy(req.ext_src_addr, NIB_IEEE_ADDRESS(), sizeof(addrExt_t));
		req.src_ep = srcEp;
		req.cid16_l = a[10];
		req.cid16_h = a[11];
		req.dst_addr_mode = mode;
		if (mode == LONG_EXADDR_DSTENDPOINT) {
			memcpy(req.dst_ext_addr, a + 13, sizeof(addrExt_t));
			req.dst_ep = dstEp;
		} else {
			req.dst_group_addr = group;
		}
		if (unbind) {
			st = aps_me_unbind_req(&req);
			if (st == APS_STATUS_SUCCESS) {
				status = ZDO_SUCCESS;
			} else if (st == APS_STATUS_INVALID_BINDING) {
				status = ZDO_NO_ENTRY;
			} else {
				status = ZDO_NOT_SUPPORTED;
			}
		} else {
			st = aps_me_bind_req(&req);
			if (st == APS_STATUS_SUCCESS) {
				status = ZDO_SUCCESS;
			} else if (st == APS_STATUS_TABLE_FULL) {
				status = ZDO_TABLE_FULL;
			} else {
				status = ZDO_NOT_SUPPORTED;
			}
		}
	}

	pdu[0] = a[0];
	pdu[1] = status;
	rspSend(ind, pdu, 2);
	(void)zb_buf_free(b);
}

/* ---- End_Device_Bind_req (zdo.md 6.8) ------------------------------------ */

/* Reply to a requester: TSN and status, to the address it asked from. */
static void edbReply(u16 dst, u8 tsn, u8 status)
{
	u8 pdu[2];

	pdu[0] = tsn;
	pdu[1] = status;
	(void)zdp_frameSend(dst, END_DEVICE_BIND_RSP_CLID, pdu, 2);
}

#if ZB_COORDINATOR_ROLE

/* One End_Device_Bind_req as parsed. */
typedef struct {
	u16 nwk;
	u8 tsn;
	u8 srcEp;
	u16 profile;
	addrExt_t ieee;
	u8 nIn;
	u16 in[ZDP_EDB_CLUSTER_MAX];
	u8 nOut;
	u16 out[ZDP_EDB_CLUSTER_MAX];
} _attribute_aligned_(4) edbReq_t;

/* One Bind_req or Unbind_req to send: source device, cluster, destination. */
typedef struct {
	u16 srcNwk;
	addrExt_t srcIeee;
	u8 srcEp;
	u16 cluster;
	addrExt_t dstIeee;
	u8 dstEp;
} _attribute_aligned_(4) edbJob_t;

enum {
	EDB_IDLE,
	EDB_HELD,   /* the first request waits for its partner */
	EDB_RUNNING /* requests are being sent, one at a time */
};

static u8 edbState;
static edbReq_t edbHeld;
static edbJob_t edbJobs[ZDP_EDB_CLUSTER_MAX];
static u8 edbJobN;
static u8 edbCur;
static bool edbBind;
static bool edbFirst;
static ev_timer_event_t edbTimer;

static int edbTimeout(void *arg);

static void edbDisarm(void)
{
	if (ev_timer_exist(&edbTimer)) {
		ev_unon_timer(&edbTimer);
	}
}

static void edbFinish(void)
{
	edbState = EDB_IDLE;
	edbDisarm();
}

static void edbArm(void)
{
	edbDisarm();
	edbTimer.cb = edbTimeout;
	ev_on_timer(&edbTimer, ZDP_EDB_WAIT_MS);
}

/* Timer: the partner did not come, or a step got no response. */
static int edbTimeout(void *arg)
{
	(void)arg;
	if (edbState == EDB_HELD) {
		edbReply(edbHeld.nwk, edbHeld.tsn, ZDO_TIMEOUT);
	}
	edbState = EDB_IDLE;
	return -1;
}

static void edbStepSend(void);

/* Response to a Bind_req or Unbind_req of the procedure. */
static void edbRspCb(void *p)
{
	zdo_zdpDataInd_t *ind = (zdo_zdpDataInd_t *)p;
	u8 st = ZDO_NOT_SUPPORTED;

	if (edbState != EDB_RUNNING) {
		return;
	}
	if (ind != NULL && ind->zpdu != NULL && ind->length >= 2) {
		st = ind->zpdu[1];
	}
	if (edbFirst) {
		/* The first Unbind_req decides: NO_ENTRY means the binding is made. */
		edbFirst = FALSE;
		edbBind = (st == ZDO_NO_ENTRY);
		edbCur = edbBind ? 0 : 1;
	} else {
		edbCur++;
	}
	if (edbCur >= edbJobN) {
		edbFinish();
		return;
	}
	edbStepSend();
}

static void edbStepSend(void)
{
	edbJob_t *j = &edbJobs[edbCur];
	u8 pdu[22];
	zdo_zdp_req_t req;

	pdu[0] = zdp_seqNext();
	memcpy(pdu + 1, j->srcIeee, sizeof(addrExt_t));
	pdu[9] = j->srcEp;
	(void)zbi_put16(pdu + 10, j->cluster);
	pdu[12] = LONG_EXADDR_DSTENDPOINT;
	memcpy(pdu + 13, j->dstIeee, sizeof(addrExt_t));
	pdu[21] = j->dstEp;

	memset(&req, 0, sizeof req);
	req.zdu = pdu;
	req.zduLen = sizeof pdu;
	req.dst_nwk_addr = j->srcNwk;
	req.dst_addr_mode = SHORT_ADDR_MODE;
	req.cluster_id = edbBind ? BIND_REQ_CLID : UNBIND_REQ_CLID;
	req.zdpSeqNum = pdu[0];
	req.zdoRspReceivedIndCb = edbRspCb;
	zdo_send_req(&req);
	edbArm();
}

/* Jobs of a matched pair (zdo.md 6.8): each cluster that one device
 * outputs and the other inputs; the output device is the source. Returns the
 * number of jobs, at most ZDP_EDB_CLUSTER_MAX. */
static u8 edbBuildJobs(const edbReq_t *first, const edbReq_t *second)
{
	u8 n = 0, i, j;

	for (i = 0; i < first->nOut && n < ZDP_EDB_CLUSTER_MAX; i++) {
		for (j = 0; j < second->nIn && n < ZDP_EDB_CLUSTER_MAX; j++) {
			if (first->out[i] == second->in[j]) {
				edbJob_t *d = &edbJobs[n++];

				d->srcNwk = first->nwk;
				memcpy(d->srcIeee, first->ieee, sizeof(addrExt_t));
				d->srcEp = first->srcEp;
				d->cluster = first->out[i];
				memcpy(d->dstIeee, second->ieee, sizeof(addrExt_t));
				d->dstEp = second->srcEp;
			}
		}
	}
	for (i = 0; i < second->nOut && n < ZDP_EDB_CLUSTER_MAX; i++) {
		for (j = 0; j < first->nIn && n < ZDP_EDB_CLUSTER_MAX; j++) {
			if (second->out[i] == first->in[j]) {
				edbJob_t *d = &edbJobs[n++];

				d->srcNwk = second->nwk;
				memcpy(d->srcIeee, second->ieee, sizeof(addrExt_t));
				d->srcEp = second->srcEp;
				d->cluster = second->out[i];
				memcpy(d->dstIeee, first->ieee, sizeof(addrExt_t));
				d->dstEp = first->srcEp;
			}
		}
	}
	return n;
}

#endif /* ZB_COORDINATOR_ROLE */

void zdo_endDeviceBindIndicate(void *buf)
{
	zb_buf_t *b = (zb_buf_t *)buf;
	aps_data_ind_t *ind = (aps_data_ind_t *)b->buf;
	const u8 *a = ind->asdu;

	if (isBroadcastReq(ind) || a == NULL || ind->asduLength < 1) {
		(void)zb_buf_free(b);
		return;
	}
#if ZB_COORDINATOR_ROLE
	{
		edbReq_t r;
		u16 len = ind->asduLength;
		u8 nOut;
		u8 i;

		if (edbState == EDB_RUNNING) {
			/* A procedure is under way: the request is not answered. */
			(void)zb_buf_free(b);
			return;
		}
		/* TSN, target (2), source IEEE (8), endpoint, profile (2), in count. */
		if (len < 15) {
			(void)zb_buf_free(b);
			return;
		}
		memset(&r, 0, sizeof r);
		r.nwk = ind->src_short_addr;
		r.tsn = a[0];
		memcpy(r.ieee, a + 3, sizeof(addrExt_t));
		r.srcEp = a[11];
		r.profile = zbi_get16(a + 12);
		r.nIn = a[14];
		if (r.nIn > ZDP_EDB_CLUSTER_MAX || len < 16 + 2 * (u16)r.nIn) {
			(void)zb_buf_free(b);
			return;
		}
		for (i = 0; i < r.nIn; i++) {
			r.in[i] = zbi_get16(a + 15 + 2 * i);
		}
		nOut = a[15 + 2 * r.nIn];
		if (nOut > ZDP_EDB_CLUSTER_MAX || len < 16 + 2 * ((u16)r.nIn + nOut)) {
			(void)zb_buf_free(b);
			return;
		}
		r.nOut = nOut;
		for (i = 0; i < r.nOut; i++) {
			r.out[i] = zbi_get16(a + 16 + 2 * r.nIn + 2 * i);
		}

		if (r.srcEp == 0 || r.srcEp == 0xff) {
			edbReply(r.nwk, r.tsn, ZDO_INVALID_EP);
			if (edbState == EDB_HELD) {
				edbReply(edbHeld.nwk, edbHeld.tsn, ZDO_INVALID_EP);
			}
			edbFinish();
		} else if (edbState == EDB_IDLE) {
			edbHeld = r;
			edbState = EDB_HELD;
			edbArm();
		} else {
			/* EDB_HELD: this is the partner. */
			u8 jobs;

			edbDisarm();
			if (edbHeld.profile != r.profile &&
			    edbHeld.profile != WILDCARD_PROFILE_ID &&
			    r.profile != WILDCARD_PROFILE_ID) {
				jobs = 0;
			} else {
				jobs = edbBuildJobs(&edbHeld, &r);
			}
			if (jobs == 0) {
				edbReply(edbHeld.nwk, edbHeld.tsn, ZDO_NO_MATCH);
				edbReply(r.nwk, r.tsn, ZDO_NO_MATCH);
				edbFinish();
			} else {
				edbReply(edbHeld.nwk, edbHeld.tsn, ZDO_SUCCESS);
				edbReply(r.nwk, r.tsn, ZDO_SUCCESS);
				edbJobN = jobs;
				edbState = EDB_RUNNING;
				edbFirst = TRUE;
				edbBind = FALSE;
				edbCur = 0;
				edbStepSend();
			}
		}
	}
#else
	/* Routers and end devices do not serve End_Device_Bind_req. */
	edbReply(ind->src_short_addr, a[0], ZDO_NOT_SUPPORTED);
#endif
	(void)zb_buf_free(b);
}
