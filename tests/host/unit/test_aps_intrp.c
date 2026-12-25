/* SOURCES: src/aps/aps_intrp.c src/nwk/nwk_tx.c
 * ROLE: ed */
/* Inter-PAN as seen from outside (aps.md 9, 11.4, Annex G): the MAC request a
 * frame leaves as, its confirm, and the indication of a received frame. */
#include "zbi.h"
#include "zb_buffer.h"
#include "tl_zb_mac.h"
#include "zb_af.h"
#include "nwk_int.h"
#include "aps_int.h"
#include "test.h"

int snprintf(char *, __SIZE_TYPE__, const char *, ...);

zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
ss_info_base_t ss_ib;
aps_pib_attributes_t aps_ib;
u8 NWK_HEADER_SRC_IEEE_INCLUDE;
extern u16 aps_interPanPeerPanId;

static char log_[4096];
static int len_;
#define LOG(...) (len_ += snprintf(log_ + len_, sizeof log_ - len_, __VA_ARGS__))

static zb_buf_t buf;
static af_simple_descriptor_t sd;
static u8 listed; /* endpoint whose descriptor lists cluster 0x1000 */

static void logHex(const u8 *p, int n)
{
	while (n-- > 0) {
		LOG("%02x", *p++);
	}
}

static bool saw(const char *s)
{
	bool r = strcmp(log_, s) == 0;

	if (!r) {
		__builtin_printf("trace: %s\nwanted: %s\n", log_, s);
	}
	len_ = 0;
	log_[0] = 0;
	return r;
}

u8 zb_buf_free(zb_buf_t *b)
{
	LOG("free ");
	return SUCCESS;
}

void aps_cnfFill(apsdeDataConf_t *cnf, const aps_data_req_t *req)
{
	memset(cnf, 0, sizeof *cnf);
	cnf->dstAddrMode = req->dst_addr_mode;
	cnf->srcEndpoint = req->src_endpoint;
	cnf->handle = req->handle;
	cnf->apsCnt = req->apsCnt;
	cnf->clusterId = req->cluster_id;
}

void aps_confirm(const apsdeDataConf_t *c, u8 status)
{
	LOG("cnf m%u e%u/%u c%04x h%u n%u st%u ", c->dstAddrMode, c->srcEndpoint, c->dstEndpoint,
	    c->clusterId, c->handle, c->apsCnt, status);
}

u8 aps_hdrBuild(u8 *p, const aps_hdr_t *h)
{
	u8 *q = p;

	*q++ = h->fc;
	if (APS_FC_DELIVERY(h->fc) == APS_DELIVERY_GROUP) {
		q = zbi_put16(q, h->group);
	}
	q = zbi_put16(q, h->cluster);
	q = zbi_put16(q, h->profile);
	return (u8)(q - p);
}

void tl_zbMacMcpsDataRequestProc(void *arg)
{
	zb_buf_t *b = arg;
	zb_mscp_data_req_t r;

	memcpy(&r, b->buf, sizeof r);
	LOG("mac pan %04x src %u:%02x dst %u:", r.dstPanId, r.srcAddr.addrMode,
	    r.srcAddr.addr.extAddr[0], r.dstAddr.addrMode);
	if (r.dstAddr.addrMode == ZB_ADDR_64BIT_DEV) {
		logHex(r.dstAddr.addr.extAddr, 8);
	} else {
		LOG("%04x", r.dstAddr.addr.shortAddr);
	}
	LOG(" opt %u h%u ", r.txOptions, r.msduHandle);
	logHex(r.msdu, r.msduLength);
	LOG(" at %d ", (int)(r.msdu - b->buf));
}

u8 tl_zbTaskPost(tl_zb_callback_t func, void *arg)
{
	zb_buf_t *b = arg;

	if (func == aps_nwk_data_confirm_cb) {
		nlde_data_cnf_t c;

		memcpy(&c, b->buf, sizeof c);
		LOG("nwkcnf h%u st%u ", c.nsduHandle, c.status);
		return ZB_RET_OK;
	}
	CHECK(func == af_aps_data_entry);
	{
		aps_data_ind_t i;

		memcpy(&i, b->buf, sizeof i);
		LOG("ind m%u %04x ep%u from %u:", i.dst_addr_mode, i.dst_addr, i.dst_ep,
		    i.src_addr_mode);
		if (i.src_addr_mode == APS_LONG_SRCADDR_WITHEP) {
			logHex(i.src_ext_addr, 8);
		} else {
			LOG("%04x", i.src_short_addr);
		}
		LOG(" mac %04x pr%04x c%04x len %u rx %u lqi %u st %u sec %u/%u ", i.srcMacAddr,
		    i.profile_id, i.cluster_id, i.asduLength, (unsigned)i.rx_tick, i.lqi, i.status,
		    i.security_status, i.aps_counter);
		logHex(i.asdu, i.asduLength);
	}
	return ZB_RET_OK;
}

af_simple_descriptor_t *af_simpleDescGet(u8 ep)
{
	return (ep == 2 || ep == listed) ? (sd.endpoint = ep, &sd) : NULL;
}

bool af_clsuterIdMatched(u16 clusterId, af_simple_descriptor_t *d)
{
	return clusterId == 0x1000 && d->endpoint == listed;
}

static void send(u8 mode, u16 dst, u8 handle, u8 len)
{
	aps_data_req_t r;
	u8 i;

	memset(&r, 0, sizeof r);
	memset(&buf, 0xee, sizeof buf);
	r.dst_addr_mode = mode;
	if (mode == APS_LONG_DSTADDR_WITHEP) {
		memset(r.aps_addr.dst_ext_addr, (u8)dst, 8);
	} else {
		r.aps_addr.dst_short_addr = dst;
	}
	r.aps_addr.dst_endpoint = 9;
	r.src_endpoint = 3;
	r.cluster_id = 0x1000;
	r.profile_id = 0xc05e;
	r.handle = handle;
	r.apsCnt = 0x42;
	r.asdu = buf.buf + 80;
	r.asdu_length = len;
	for (i = 0; i < len; i++) {
		r.asdu[i] = (u8)(0xa0 + i);
	}
	memcpy(buf.buf, &r, sizeof r);
	aps_interPanSend(&buf);
}

static bool noEvBuf;
static int evHeld;

u8 *ev_buf_allocate(u16 size)
{
	static u32 mem[64];

	if (noEvBuf || size > sizeof mem || evHeld != 0) {
		return NULL;
	}
	evHeld++;
	return (u8 *)mem;
}

buf_sts_t ev_buf_free(u8 *p)
{
	(void)p;
	evHeld--;
	return BUFFER_SUCC;
}

static void sending(void)
{
	aps_data_req_t r;

	NIB_NETWORK_ADDRESS() = 0x1234;
	memset(NIB_IEEE_ADDRESS(), 0x77, 8);

	/* Short, group and IEEE destinations (G.3). The stub header is 0b 00. */
	send(APS_SHORT_DSTADDR_WITHEP, 0x2222, 5, 3);
	CHECK(saw("mac pan ffff src 3:77 dst 2:ffff opt 0 h5 0b00030010"
		  "5ec0a0a1a2 at 96 "));
	send(APS_SHORT_GROUPADDR_NOEP, 0x2222, 6, 1);
	CHECK(saw("mac pan ffff src 3:77 dst 2:ffff opt 0 h6 0b000f222200105ec0a0 at 96 "));
	send(APS_LONG_DSTADDR_WITHEP, 0x55, 7, 0);
	CHECK(saw("mac pan ffff src 3:77 dst 3:5555555555555555 opt 1 h7 0b000300105ec0 at 96 "));

	/* The confirm: once per frame, the four latest only. */
	CHECK(!aps_interPanConfirm(4, 0));
	CHECK(aps_interPanConfirm(5, 1));
	CHECK(saw("cnf m2 e3/9 c1000 h5 n66 st1 "));
	CHECK(!aps_interPanConfirm(5, 1));
	CHECK(aps_interPanConfirm(6, 0) && saw("cnf m1 e3/9 c1000 h6 n66 st0 "));
	send(APS_SHORT_DSTADDR_WITHEP, 1, 8, 0);
	send(APS_SHORT_DSTADDR_WITHEP, 1, 9, 0);
	send(APS_SHORT_DSTADDR_WITHEP, 1, 10, 0);
	send(APS_SHORT_DSTADDR_WITHEP, 1, 11, 0);
	len_ = 0;
	log_[0] = 0;
	CHECK(!aps_interPanConfirm(7, 0));
	CHECK(aps_interPanConfirm(8, 0) && aps_interPanConfirm(11, 0));
	len_ = 0;
	log_[0] = 0;
	/* An internal handle is not confirmed to AF. */
	send(APS_SHORT_DSTADDR_WITHEP, 1, 0x40, 0);
	len_ = 0;
	log_[0] = 0;
	CHECK(!aps_interPanConfirm(0x40, 0));

	/* The slots are held while a confirm is awaited, and without a buffer
	 * for them the request is refused. */
	CHECK(aps_interPanConfirm(9, 0) && aps_interPanConfirm(10, 0));
	CHECK(evHeld == 0);
	noEvBuf = true;
	len_ = 0;
	log_[0] = 0;
	send(APS_SHORT_DSTADDR_WITHEP, 1, 15, 0);
	CHECK(saw("free cnf m2 e3/9 c1000 h15 n66 st174 ") && !aps_interPanConfirm(15, 0));
	noEvBuf = false;

	/* Refused, with the confirm at once. */
	send(APS_DSTADDR_EP_NOTPRESETNT, 1, 12, 1);
	CHECK(saw("free cnf m0 e3/9 c1000 h12 n66 st166 "));
	send(APS_SHORT_DSTADDR_WITHEP, 1, 13, 110);
	CHECK(saw("free cnf m2 e3/9 c1000 h13 n66 st160 "));
	send(APS_SHORT_DSTADDR_WITHEP, 1, 0x41, 110);
	CHECK(saw("free "));
	/* The longest ASDU of each form, and one octet more. */
	send(APS_SHORT_DSTADDR_WITHEP, 1, 0x41, ZB_BUF_SIZE - 103);
	CHECK(strncmp(log_, "mac ", 4) == 0);
	len_ = 0;
	send(APS_SHORT_DSTADDR_WITHEP, 1, 0x41, ZB_BUF_SIZE - 102);
	CHECK(saw("free "));
	send(APS_SHORT_GROUPADDR_NOEP, 1, 0x41, ZB_BUF_SIZE - 105);
	CHECK(strncmp(log_, "mac ", 4) == 0);
	len_ = 0;
	send(APS_SHORT_GROUPADDR_NOEP, 1, 0x41, ZB_BUF_SIZE - 104);
	CHECK(saw("free "));

	memset(&r, 0, sizeof r);
	r.dst_addr_mode = APS_SHORT_DSTADDR_WITHEP;
	r.handle = 14;
	r.asdu_length = 1;
	memcpy(buf.buf, &r, sizeof r);
	aps_interPanSend(&buf);
	CHECK(saw("free cnf m2 e0/0 c0000 h14 n0 st166 "));
	r.asdu = (u8 *)((__UINTPTR_TYPE__)buf.buf - 1);
	memcpy(buf.buf, &r, sizeof r);
	aps_interPanSend(&buf);
	CHECK(saw("free cnf m2 e0/0 c0000 h14 n0 st166 "));
	r.asdu = (u8 *)((__UINTPTR_TYPE__)buf.buf + sizeof buf.buf);
	memcpy(buf.buf, &r, sizeof r);
	aps_interPanSend(&buf);
	CHECK(saw("free cnf m2 e0/0 c0000 h14 n0 st166 "));
}

/* The NWK request on its own: APS transmission uses it too. */
static void nwkRequest(void)
{
	nlde_data_req_t r;

	memset(&r, 0, sizeof r);
	r.ndsuHandle = 3;
	r.nsduLen = 4;
	r.addrMode = ZB_ADDR_16BIT_DEV_OR_BROADCAST;
	memcpy(buf.buf, &r, sizeof r);
	nwk_interPanDataReq(&buf, 0x1111);
	CHECK(saw("nwkcnf h3 st193 "));
	r.nsdu = buf.buf + 3;
	memcpy(buf.buf, &r, sizeof r);
	nwk_interPanDataReq(&buf, 0x1111);
	CHECK(saw("nwkcnf h3 st193 "));
	r.nsdu = buf.buf + sizeof buf.buf - 3;
	memcpy(buf.buf, &r, sizeof r);
	nwk_interPanDataReq(&buf, 0x1111);
	CHECK(saw("nwkcnf h3 st193 "));
}

static void receive(const u8 *f, u8 n, u8 srcMode, u16 at)
{
	zb_mscp_data_ind_t m;

	memset(&m, 0, sizeof m);
	memset(&buf, 0, sizeof buf);
	m.msdu = buf.buf + at;
	m.msduLength = n;
	m.srcPanId = 0xbeef;
	m.srcAddr.addrMode = srcMode;
	if (srcMode == ZB_ADDR_64BIT_DEV) {
		memset(m.srcAddr.addr.extAddr, 0x66, 8);
	} else {
		m.srcAddr.addr.shortAddr = 0x4444;
	}
	m.timestamp = 1000;
	m.mpduLinkQuality = 200;
	memcpy(buf.buf, &m, sizeof m);
	if (at + n <= sizeof buf.buf) {
		memcpy(buf.buf + at, f, n);
	}
	aps_interPanDataIndCb(&buf);
}

static void receiving(void)
{
	static const u8 uni[] = {0x0b, 0, 0x03, 0x00, 0x10, 0x5e, 0xc0, 1, 2, 3};
	static const u8 grp[] = {0x0b, 0, 0x0f, 0x34, 0x12, 0x00, 0x10, 0x5e, 0xc0, 9};
	static const u8 data[] = {0x0b, 0, 0x00, 0x00, 0x10, 0x5e, 0xc0};
	static const u8 dlv[] = {0x0b, 0, 0x07, 0x00, 0x10, 0x5e, 0xc0};
	static const u8 other[] = {0x0b, 0, 0x03, 0x01, 0x10, 0x5e, 0xc0};

	listed = 5;
	receive(uni, sizeof uni, ZB_ADDR_64BIT_DEV, 70);
	CHECK(saw("ind m2 1234 ep5 from 3:6666666666666666 mac ffff pr"
		  "c05e c1000 len 3 rx 1000 "
		  "lqi 200 st 0 sec 0/0 010203"));
	CHECK(aps_interPanPeerPanId == 0xbeef);
	receive(grp, sizeof grp, ZB_ADDR_16BIT_DEV_OR_BROADCAST, 70);
	CHECK(saw("ind m1 1234 ep5 from 2:4444 mac 4444 prc05e c1000 len 1 rx 1000 lqi 200 "
		  "st 0 sec 0/0 09"));
	receive(data, sizeof data, 2, 70);
	CHECK(saw("free "));
	receive(dlv, sizeof dlv, 2, 70);
	CHECK(saw("free "));
	receive(other, sizeof other, 2, 70);
	CHECK(saw("free "));
	receive(uni, 6, 2, 70);
	CHECK(saw("free "));
	receive(grp, 8, 2, 70);
	CHECK(saw("free "));
	receive(uni, 2, 2, 70);
	CHECK(saw("free "));
	receive(uni, sizeof uni, 2, sizeof buf.buf - 4);
	CHECK(saw("free "));
	listed = 0;
	receive(uni, sizeof uni, 2, 70);
	CHECK(saw("free "));
}

int main(void)
{
	sending();
	nwkRequest();
	receiving();
	return t_failed != 0;
}
