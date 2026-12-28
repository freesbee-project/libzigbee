/* SOURCES: src/zdo/zdp_server.c src/common/zbi_le.c
 * ROLE: coordinator */
/* End_Device_Bind as seen from outside (zdo.md 6.8): two requests in, the
 * responses, and the Unbind or Bind requests that follow. */
#include "zbi.h"
#include "zdo_int.h"
#include "zb_buffer.h"
#include "test.h"

int snprintf(char *, __SIZE_TYPE__, const char *, ...);

static char log_[4096];
static int len_;
#define LOG(...) (len_ += snprintf(log_ + len_, sizeof log_ - len_, __VA_ARGS__))

zb_info_t g_zbInfo;
bool NWK_HEADER_SRC_IEEE_INCLUDE;
static zb_buf_t buf;
static zdo_callback rspCb;
static u8 seq;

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

u8 zb_buf_free(zb_buf_t *b)
{
	return SUCCESS;
}

u8 zdp_seqNext(void)
{
	return ++seq;
}

bool zdp_frameSend(u16 dst, u16 cluster, const u8 *payload, u8 len)
{
	LOG("rsp %04x c%04x tsn%u st%u ", dst, cluster, payload[0], payload[1]);
	CHECK(len == 2);
	return TRUE;
}

void zdo_send_req(zdo_zdp_req_t *req)
{
	int i;

	LOG("req %04x c%04x ", req->dst_nwk_addr, req->cluster_id);
	CHECK(req->dst_addr_mode == SHORT_ADDR_MODE && req->zdpSeqNum == req->zdu[0]);
	for (i = 1; i < req->zduLen; i++) {
		LOG("%02x", req->zdu[i]);
	}
	LOG(" ");
	rspCb = req->zdoRspReceivedIndCb;
}

/* End_Device_Bind_req from src: TSN, target, IEEE of src (its low octet
 * repeated), endpoint, profile, input and output clusters. */
static void request(u16 src, u8 tsn, u8 ep, u16 profile, const u16 *in, u8 nIn, const u16 *out,
		    u8 nOut)
{
	aps_data_ind_t *ind = (aps_data_ind_t *)buf.buf;
	u8 *a = buf.buf + 64, *p = a;
	u8 i;

	memset(&buf, 0, sizeof buf);
	*p++ = tsn;
	p = zbi_put16(p, 0);
	memset(p, (u8)src, 8);
	p += 8;
	*p++ = ep;
	p = zbi_put16(p, profile);
	*p++ = nIn;
	for (i = 0; i < nIn; i++) {
		p = zbi_put16(p, in[i]);
	}
	*p++ = nOut;
	for (i = 0; i < nOut; i++) {
		p = zbi_put16(p, out[i]);
	}
	ind->src_short_addr = src;
	ind->dst_addr = 0;
	ind->asdu = a;
	ind->asduLength = (u16)(p - a);
	zdo_endDeviceBindIndicate(&buf);
}

static void answer(u8 status)
{
	zdo_zdpDataInd_t ind;
	u8 pdu[2] = {0, status};

	memset(&ind, 0, sizeof ind);
	ind.zpdu = pdu;
	ind.length = sizeof pdu;
	rspCb(&ind);
}

int main(void)
{
	/* The first device outputs 6 and 8 and inputs 0x300; the second inputs 8
	 * and 6 and outputs 0x300. */
	static const u16 in1[] = {0x0300}, out1[] = {0x0006, 0x0008};
	static const u16 in2[] = {0x0008, 0x0006}, out2[] = {0x0300};
	static const u16 none[] = {0x0400};

	request(0x1111, 7, 3, 0x0104, in1, 1, out1, 2);
	CHECK(saw(""));
	request(0x2222, 9, 4, 0x0104, in2, 2, out2, 1);
	CHECK(saw("rsp 1111 c8020 tsn7 st0 rsp 2222 c8020 tsn9 st0 "
		  "req 1111 c0022 111111111111111103060003222222222222222204 "));
	/* Nothing is answered while it runs. */
	request(0x3333, 1, 1, 0x0104, in1, 1, out1, 2);
	CHECK(saw(""));
	/* No entry: the bindings are made, from the first job again. */
	answer(ZDO_NO_ENTRY);
	CHECK(saw("req 1111 c0021 111111111111111103060003222222222222222204 "));
	answer(ZDO_SUCCESS);
	CHECK(saw("req 1111 c0021 111111111111111103080003222222222222222204 "));
	answer(ZDO_SUCCESS);
	CHECK(saw("req 2222 c0021 222222222222222204000303111111111111111103 "));
	answer(ZDO_SUCCESS);
	CHECK(saw(""));

	/* The pair again: the unbinding goes on from the second job. */
	request(0x2222, 9, 4, 0xffff, in2, 2, out2, 1);
	request(0x1111, 7, 3, 0x0104, in1, 1, out1, 2);
	CHECK(saw("rsp 2222 c8020 tsn9 st0 rsp 1111 c8020 tsn7 st0 "
		  "req 2222 c0022 222222222222222204000303111111111111111103 "));
	answer(ZDO_SUCCESS);
	CHECK(saw("req 1111 c0022 111111111111111103060003222222222222222204 "));
	answer(ZDO_SUCCESS);
	CHECK(saw("req 1111 c0022 111111111111111103080003222222222222222204 "));
	answer(ZDO_SUCCESS);
	CHECK(saw(""));

	/* No common cluster, and a profile that differs. */
	request(0x1111, 7, 3, 0x0104, none, 1, none, 1);
	request(0x2222, 9, 4, 0x0104, in2, 2, out2, 1);
	CHECK(saw("rsp 1111 c8020 tsn7 st134 rsp 2222 c8020 tsn9 st134 "));
	request(0x1111, 7, 3, 0x0104, in1, 1, out1, 2);
	request(0x2222, 9, 4, 0x0105, in2, 2, out2, 1);
	CHECK(saw("rsp 1111 c8020 tsn7 st134 rsp 2222 c8020 tsn9 st134 "));
	/* A bad endpoint ends the held request too. */
	request(0x1111, 7, 3, 0x0104, in1, 1, out1, 2);
	request(0x2222, 9, 0, 0x0104, in2, 2, out2, 1);
	CHECK(saw("rsp 2222 c8020 tsn9 st130 rsp 1111 c8020 tsn7 st130 "));

	/* The data of a procedure is held only while one runs; without a
	 * buffer for it the first request is refused. */
	CHECK(evHeld == 0);
	noEvBuf = true;
	request(0x1111, 7, 3, 0x0104, in1, 1, out1, 2);
	CHECK(saw("rsp 1111 c8020 tsn7 st140 ") && evHeld == 0);
	return t_failed != 0;
}
