/* SOURCES: src/nwk/nwk_route.c
 * ROLE: router */
/* The route to a group serves group frames only (R22 3.6.6.2.2), a route reply
 * counts every link once (3.6.3.5.3), and a link failure addressed to this
 * device ends the route to the address it names (3.6.3.7). */
#include "zbi.h"
#include "nwk_int.h"
#include "test.h"

bool NWK_HEADER_SRC_IEEE_INCLUDE = TRUE;
zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
ss_info_base_t ss_ib;
nwk_routingTabEntry_t g_routingTab[8];
u16 ROUTING_TABLE_SIZE = 8;
sys_diagnostics_t g_sysDiags;
u8 NWKC_INITIAL_RREQ_RETRIES = 3;
u8 NWKC_RREQ_RETRIES = 2;
u8 NWKC_TRANSFAILURE_CNT_THRESHOLD = 2;
u8 NWK_COST_THRESHOLD_ONEHOP = 7;
u8 NWK_NEIGHBOR_SEND_OUTGOING_THRESHOLD = 7;
tl_zb_neighbor_entry_t g_zb_neighborTbl;
const addrExt_t g_zero_addr;

static tl_zb_normal_neighbor_entry_t neighbour;
static int indications;

tl_zb_normal_neighbor_entry_t *nwk_neTblGetByShortAddr(u16 addr)
{
	return addr == 0x3333 ? &neighbour : NULL;
}

u8 nwk_linkCost(const tl_zb_normal_neighbor_entry_t *e)
{
	(void)e;
	return 3;
}

void tl_zbNwkNlmeNwkStatusInd(void *arg, u16 addr, nwk_statusCode_t status)
{
	(void)arg;
	(void)addr;
	(void)status;
	indications++;
}

static u16 hop(u16 dst, bool group)
{
	nwk_frame_t f;

	memset(&f, 0, sizeof f);
	f.hdr.dstAddr = dst;
	f.hdr.radius = 10;
	f.hdr.frameControl.frameType = FRAME_TYPE_DATA;
	f.hdr.frameControl.multicastFlg = group;
	return nwk_routeNextHop(&f, FALSE, 0);
}

static void discover(u16 dst, bool group)
{
	static zb_buf_t buf;
	nwk_rx_t rx;
	nwkCmd_t cmd;

	CHECK(nwk_routeDiscover(dst, group));
	memset(&rx, 0, sizeof rx);
	memset(&cmd, 0, sizeof cmd);
	rx.buf = &buf;
	rx.macSrc = 0x3333;
	cmd.rrep.originatorAddr = 0x1234;
	cmd.rrep.responderAddr = dst;
	cmd.rrep.routeReqId = 0;
	/* the identifier is the only one that can match */
	for (cmd.rrep.routeReqId = 1; cmd.rrep.routeReqId < 4; cmd.rrep.routeReqId++) {
		cmd.rrep.pathCost = 5;
		cmd.rrep.options.multicast = group;
		nwk_routeReplyCmd(&rx, &cmd);
	}
}

static nwk_routingTabEntry_t *entry(u16 dst)
{
	int i;

	for (i = 0; i < 8; i++) {
		if (g_routingTab[i].dstAddr == dst) {
			return &g_routingTab[i];
		}
	}
	return NULL;
}

int main(void)
{
	static zb_buf_t buf;
	nwk_rx_t rx;
	nwkCmd_t cmd;

	g_zbNwkCtx.joined = 1;
	g_zbNIB.nwkAddr = 0x1234;
	nwk_routeInit();

	discover(0x0100, TRUE);
	CHECK(entry(0x0100) != NULL && entry(0x0100)->residCost == 5);
	CHECK(hop(0x0100, FALSE) == ZBI_ADDR_NONE);
	CHECK(hop(0x0100, TRUE) == 0x3333);

	discover(0x5555, FALSE);
	CHECK(hop(0x5555, TRUE) == ZBI_ADDR_NONE);
	CHECK(hop(0x5555, FALSE) == 0x3333);

	memset(&rx, 0, sizeof rx);
	memset(&cmd, 0, sizeof cmd);
	rx.buf = &buf;
	rx.macSrc = 0x3333;
	rx.hdr.dstAddr = 0x1234;
	rx.hdr.radius = 5;
	cmd.cmdId = NWK_CMD_NETWORK_STATUS;
	cmd.nwkStatus.statusCode = NWK_COMMAND_STATUS_NONE_TREE_LINK_FAILURE;
	cmd.nwkStatus.dstAddr = 0x5555;
	nwk_statusCmd(&rx, &cmd);
	CHECK(indications == 1);
	CHECK(hop(0x5555, FALSE) == ZBI_ADDR_NONE);
	return t_failed != 0;
}
