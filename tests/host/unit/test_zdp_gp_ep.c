/* SOURCES: src/zdo/zdp_server.c
 * ROLE: router */
/* Active_EP_rsp and Match_Desc_rsp name the Green Power endpoint 242 like any
 * other registered endpoint (zdo.md 6.4, 6.5). */
#include "zbi.h"
#include "zdo_int.h"
#include "zb_buffer.h"
#include "test.h"

zb_info_t g_zbInfo;
bool NWK_HEADER_SRC_IEEE_INCLUDE;
static u8 rsp[64];
static u8 rspLen;

static u16 gpIn[1] = {0x0021};
static af_simple_descriptor_t app = {0x0104, 0x0100, 1, 0, 1, 0, 0, NULL, NULL};
static af_simple_descriptor_t gp = {0xa1e0, 0x0061, 242, 0, 0, 1, 0, gpIn, NULL};

af_simple_descriptor_t *af_simpleDescGet(u8 ep)
{
	return ep == 1 ? &app : ep == 242 ? &gp : NULL;
}

u8 zb_buf_free(zb_buf_t *b)
{
	return SUCCESS;
}

bool zdp_frameSend(u16 dst, u16 cluster, const u8 *payload, u8 len)
{
	memcpy(rsp, payload, len);
	rspLen = len;
	return TRUE;
}

static void request(void (*serve)(void *), const u8 *asdu, u8 len)
{
	static zb_buf_t buf;
	static u8 a[32];
	aps_data_ind_t ind;

	memset(&ind, 0, sizeof ind);
	memcpy(a, asdu, len);
	ind.asdu = a;
	ind.asduLength = len;
	ind.dst_addr = 0x1234;
	ind.src_short_addr = 0x0001;
	memcpy(buf.buf, &ind, sizeof ind);
	rspLen = 0;
	serve(&buf);
}

int main(void)
{
	static const u8 activeEp[] = {7, 0x34, 0x12};
	/* Profile of endpoint 242, its in cluster. */
	static const u8 match[] = {8, 0x34, 0x12, 0xe0, 0xa1, 1, 0x21, 0x00, 0};

	g_zbNIB.nwkAddr = 0x1234;

	request(zdo_activeEpIndicate, activeEp, sizeof activeEp);
	CHECK(rspLen == 7 && rsp[1] == 0 && rsp[4] == 2);
	CHECK(rsp[5] == 1 && rsp[6] == 242);

	request(zdo_matchDescriptorIndicate, match, sizeof match);
	CHECK(rspLen == 6 && rsp[1] == 0 && rsp[4] == 1);
	CHECK(rsp[5] == 242);
	return t_failed != 0;
}
