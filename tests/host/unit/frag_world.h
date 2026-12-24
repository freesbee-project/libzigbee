/* SPDX-License-Identifier: Apache-2.0 */
/* Host tests only: everything the fragmentation code calls outside itself.
 * Each call that is visible to others appends to a trace. */
#ifndef HOST_FRAG_WORLD_H
#define HOST_FRAG_WORLD_H

#include "zbi.h"
#include "zb_buffer.h"
#include "ev_buffer.h"
#include "ev_timer.h"
#include "nwk.h"
#include "aps_int.h"
#include "fake_timer.h"

/* The host's own headers clash with the types of the SDK. */
int vsnprintf(char *, __SIZE_TYPE__, const char *, __builtin_va_list);
void *malloc(__SIZE_TYPE__);
void free(void *);

zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
aps_pib_attributes_t aps_ib;
u8 APS_ACK_EXPIRY = 2;
u8 APS_MAX_FRAME_RETRIES = 3;
u8 APS_FRAGMEMT_PAYLOAD_SIZE = 32;

/* The reassembly timer: retries x expiry. Every other period is the sender's. */
#define W_RX_MS 6000u

static char w_log[1 << 16];
static int w_len;
static bool w_noBuf, w_noEvBuf, w_noHandle, w_noSecure, w_noShort, w_noExt, w_self;
static u8 w_handle;
static int w_bufs, w_evBufs;

static void w_trace(const char *fmt, ...)
{
	__builtin_va_list a;

	__builtin_va_start(a, fmt);
	if (w_len < (int)sizeof w_log - 512) {
		w_len += vsnprintf(w_log + w_len, sizeof w_log - w_len, fmt, a);
	}
	__builtin_va_end(a);
}

static void w_hex(const u8 *p, int n)
{
	while (n-- > 0) {
		w_trace("%02x", *p++);
	}
	w_trace("\n");
}

static void w_reset(void)
{
	w_len = 0;
	w_log[0] = 0;
	w_noBuf = w_noEvBuf = w_noHandle = w_noSecure = w_noShort = w_noExt = w_self = FALSE;
	w_handle = 0;
	w_bufs = w_evBufs = 0;
}

static ev_timer_event_t *w_timer(bool rxOne)
{
	int i;

	for (i = 0; i < T_TIMERS; i++) {
		if (t_timer[i] != NULL && (t_timer[i]->period == W_RX_MS) == rxOne) {
			return t_timer[i];
		}
	}
	return NULL;
}

/* Lets one of the two timers expire and records what it does next. */
static void w_expire(bool rxOne)
{
	ev_timer_event_t *e = w_timer(rxOne);
	int r;

	if (e == NULL) {
		return;
	}
	r = e->cb(e->data);
	w_trace("timer %d %d\n", rxOne, r);
	if (r < 0) {
		ev_unon_timer(e);
	} else if (r > 0) {
		e->period = (u32)r;
	}
}

u8 aps_handleAlloc(void)
{
	return w_noHandle ? 0xff : (u8)(w_handle++ & 0x3f);
}

zb_buf_t *zb_buf_allocate(void)
{
	static zb_buf_t pool[8];
	static int n;
	zb_buf_t *b;

	if (w_noBuf) {
		return NULL;
	}
	w_bufs++;
	b = &pool[n++ & 7];
	memset(b, 0xee, sizeof *b);
	return b;
}

u8 zb_buf_free(zb_buf_t *b)
{
	(void)b;
	w_bufs--;
	w_trace("free\n");
	return SUCCESS;
}

u8 *ev_buf_allocate(u16 size)
{
	u8 *p;

	if (w_noEvBuf) {
		return NULL;
	}
	w_evBufs++;
	p = malloc(size);
	memset(p, 0xaa, size);
	w_trace("ev %u\n", size);
	return p;
}

buf_sts_t ev_buf_free(u8 *p)
{
	w_evBufs--;
	free(p);
	return BUFFER_SUCC;
}

u8 aps_hdrBuild(u8 *p, const aps_hdr_t *h)
{
	p[0] = h->fc;
	p[1] = h->dstEp;
	zbi_put16(p + 2, h->cluster);
	zbi_put16(p + 4, h->profile);
	p[6] = h->srcEp;
	p[7] = h->counter;
	p[8] = h->extFc;
	p[9] = h->block;
	return 10;
}

bool ss_apsSecure(u8 *apdu, u8 hdrLen, u8 payloadLen, const addrExt_t dst, u8 keyId, bool extNonce)
{
	if (w_noSecure) {
		return FALSE;
	}
	w_trace("secure %u %u %02x %u %d\n", hdrLen, payloadLen, dst[0], keyId, extNonce);
	memset(apdu + hdrLen, 0x5a, SS_APS_AUX_LEN(keyId, extNonce));
	memset(apdu + hdrLen + SS_APS_AUX_LEN(keyId, extNonce) + payloadLen, 0xc3, SS_MIC_LEN);
	return TRUE;
}

void aps_nwkSend(zb_buf_t *buf, u8 *apdu, u8 len, u16 dst, u8 dstMode, u8 radius, bool nwkSecure,
		 bool discoverRoute, bool skipRouting, u8 handle)
{
	(void)buf;
	w_bufs--;
	w_trace("send %04x %u r%u %d%d%d h%u:", dst, dstMode, radius, nwkSecure, discoverRoute,
		skipRouting, handle);
	w_hex(apdu, len);
}

static void w_cnf(const apsdeDataConf_t *c)
{
	w_trace("cnf m%u e%u/%u c%04x h%u n%u a%04x", c->dstAddrMode, c->srcEndpoint,
		c->dstEndpoint, c->clusterId, c->handle, c->apsCnt, c->dstAddr.addr_short);
}

void aps_confirm(const apsdeDataConf_t *cnf, u8 status)
{
	w_cnf(cnf);
	w_trace(" st%u\n", status);
}

void aps_cnfFill(apsdeDataConf_t *cnf, const aps_data_req_t *req)
{
	memset(cnf, 0, sizeof *cnf);
	memcpy(&cnf->dstAddr, &req->aps_addr, sizeof cnf->dstAddr);
	cnf->dstAddrMode = req->dst_addr_mode;
	cnf->dstEndpoint = req->aps_addr.dst_endpoint;
	cnf->srcEndpoint = req->src_endpoint;
	cnf->handle = req->handle;
	cnf->apsCnt = req->apsCnt;
	cnf->clusterId = req->cluster_id;
}

void aps_reqConfirm(const aps_data_req_t *req, u8 status)
{
	apsdeDataConf_t cnf;

	aps_cnfFill(&cnf, req);
	aps_confirm(&cnf, status);
}

bool aps_dstIsSelf(u8 dstMode, const aps_address_t *addr)
{
	(void)dstMode;
	(void)addr;
	return w_self;
}

void aps_selfInd(aps_data_ind_t *ind, const aps_data_req_t *req, u8 dstEp, u8 counter, u16 len)
{
	memset(ind, 0, sizeof *ind);
	ind->dst_ep = dstEp;
	ind->cluster_id = req->cluster_id;
	ind->aps_counter = counter;
	ind->asduLength = len;
}

u8 tl_zbShortAddrByExtAddr(u16 *nwk, addrExt_t ext, u16 *idx)
{
	*idx = 0;
	*nwk = ext[1] ? 0xfffd : 0x4321;
	return w_noShort;
}

u8 tl_zbExtAddrByShortAddr(u16 nwk, addrExt_t ext, u16 *idx)
{
	*idx = 0;
	if (w_noExt) {
		return 1;
	}
	memset(ext, (u8)nwk, sizeof(addrExt_t));
	return 0;
}

bool aps_ackSend(const aps_data_ind_t *ind, const aps_hdr_t *h, bool secured, bool nwkSecured,
		 u8 block, u8 ackBits)
{
	w_trace("ack %04x n%u %d%d b%u %02x\n", ind->src_short_addr, h->counter, secured,
		nwkSecured, block, ackBits);
	return TRUE;
}

/* The delivery of a reassembled or own ASDU. */
u8 tl_zbTaskPost(tl_zb_callback_t func, void *arg)
{
	u8 *d = arg;
	aps_data_ind_t *ind = arg;
	u16 len = zbi_get16(d + sizeof(aps_data_ind_t));

	(void)func;
	w_evBufs--;
	w_trace("deliver %04x e%u c%04x n%u len %u %u %d:", ind->src_short_addr, ind->dst_ep,
		ind->cluster_id, ind->aps_counter, ind->asduLength, len,
		ind->asdu == d + sizeof(aps_data_ind_t) + 2);
	w_hex(ind->asdu, len);
	free(d);
	return ZB_RET_OK;
}

/* ---- inputs ---- */

static u8 w_asdu[600];

static aps_data_req_t w_req(u8 mode, u16 dst, bool secure)
{
	aps_data_req_t r;

	memset(&r, 0, sizeof r);
	r.dst_addr_mode = mode;
	if (mode == APS_LONG_DSTADDR_WITHEP) {
		memset(r.aps_addr.dst_ext_addr, (u8)dst, sizeof(addrExt_t));
		r.aps_addr.dst_ext_addr[1] = (u8)(dst >> 8);
	} else {
		r.aps_addr.dst_short_addr = dst;
	}
	r.aps_addr.dst_endpoint = 11;
	r.src_endpoint = 12;
	r.cluster_id = 0x0102;
	r.profile_id = 0x0304;
	r.handle = 7;
	r.apsCnt = 0x99;
	r.radius = 5;
	r.enableNWKsecurity = 1;
	r.tx_options = secure ? APS_TX_OPT_SECURITY_ENABLED : 0;
	return r;
}

/* The acknowledgement a receiver returns for the request of w_req. */
static aps_hdr_t w_ack(u8 block, u8 bits)
{
	aps_hdr_t h;

	memset(&h, 0, sizeof h);
	h.fc = APS_FC_ACK | APS_FC_EXT;
	h.counter = 0x99;
	h.cluster = 0x0102;
	h.profile = 0x0304;
	h.dstEp = 12;
	h.srcEp = 11;
	h.extFc = 1;
	h.block = block;
	h.ackBits = bits;
	return h;
}

/* One received block: extFc 1 is the first one and num the block count. */
static void w_block(u16 src, u8 cnt, u8 extFc, u8 num, u16 len)
{
	static zb_buf_t buf;
	static u8 data[600];
	aps_data_ind_t ind;
	aps_hdr_t h;
	u16 i;

	memset(&ind, 0, sizeof ind);
	memset(&h, 0, sizeof h);
	for (i = 0; i < len && i < sizeof data; i++) {
		data[i] = (u8)(cnt + 16 * (extFc == 1 ? 0 : num) + i);
	}
	ind.src_short_addr = src;
	ind.dst_ep = 3;
	ind.cluster_id = 0x0006;
	ind.aps_counter = cnt;
	ind.asdu = data;
	ind.asduLength = len;
	h.fc = APS_FC_DATA | APS_FC_EXT;
	h.dstEp = 3;
	h.counter = cnt;
	h.extFc = extFc;
	h.block = num;
	w_bufs++;
	aps_fragReceive(&buf, &ind, &h, FALSE, TRUE);
}

#endif /* HOST_FRAG_WORLD_H */
