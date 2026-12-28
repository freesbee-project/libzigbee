/* SOURCES: src/zdo/zdp_server.c
 * ROLE: router */
/* Simple_Desc_rsp carries a descriptor as long as an unfragmented frame takes:
 * 33 clusters, three fewer with the source IEEE address in the NWK header. */
#include "zbi.h"
#include "zdo_int.h"
#include "zb_buffer.h"
#include "test.h"

zb_info_t g_zbInfo;
bool NWK_HEADER_SRC_IEEE_INCLUDE;
static u8 rsp[128];
static u8 rspLen;

static u16 clusters[255];
static af_simple_descriptor_t app = {0x0104, 0x0100, 1, 0, 1, 0, 0, clusters, clusters};

af_simple_descriptor_t *af_simpleDescGet(u8 ep)
{
	return ep == 1 ? &app : NULL;
}

u8 zb_buf_free(zb_buf_t *b)
{
	return SUCCESS;
}

bool zdp_frameSend(u16 dst, u16 cluster, const u8 *payload, u8 len)
{
	CHECK(len <= sizeof rsp);
	memcpy(rsp, payload, len);
	rspLen = len;
	return TRUE;
}

static void request(u8 in, u8 out)
{
	static zb_buf_t buf;
	static u8 a[] = {7, 0x34, 0x12, 1};
	aps_data_ind_t ind;

	app.app_in_cluster_count = in;
	app.app_out_cluster_count = out;
	memset(&ind, 0, sizeof ind);
	ind.asdu = a;
	ind.asduLength = sizeof a;
	ind.cluster_id = SIMPLE_DESC_REQ_CLID;
	ind.dst_addr = 0x1234;
	ind.src_short_addr = 0x0001;
	memcpy(buf.buf, &ind, sizeof ind);
	rspLen = 0;
	zdo_descriptorsIndicate(&buf);
}

/* TSN, status, address, length, then the descriptor: 8 octets and the
 * clusters. */
static bool answered(u8 in, u8 out)
{
	unsigned int size = 8u + 2u * (in + out);

	request(in, out);
	return rsp[1] == ZDO_SUCCESS && rsp[4] == size && rspLen == 5u + size;
}

static bool refused(u8 in, u8 out)
{
	request(in, out);
	return rsp[1] == ZDO_INSUFFICIENT_SPACE && rsp[4] == 0 && rspLen == 5;
}

int main(void)
{
	g_zbNIB.nwkAddr = 0x1234;

	CHECK(answered(10, 10));
	CHECK(answered(20, 13));
	CHECK(refused(20, 14));
	/* Sizes past 255 octets do not wrap round to an accepted one. */
	CHECK(refused(100, 28));

	NWK_HEADER_SRC_IEEE_INCLUDE = TRUE;
	CHECK(answered(20, 10));
	CHECK(refused(20, 11));
	return t_failed != 0;
}
