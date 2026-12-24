/* SOURCES: src/nwk/nwk_route.c src/nwk/nwk_util.c
 * ROLE: router */
/* A route reply for a request of another device names that request: its
 * originator and identifier, whether this device answers it or relays the reply
 * (nwk-routing.md 4.4, 4.5). */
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
static nwkCmd_t sent;
static int replies;

tl_zb_normal_neighbor_entry_t *nwk_neTblGetByShortAddr(u16 addr)
{
	return addr == 0x3333 ? &neighbour : NULL;
}

u8 nwk_linkCost(const tl_zb_normal_neighbor_entry_t *e)
{
	(void)e;
	return 3;
}

bool nwk_cmdFrame(nwk_frame_t *f, const nwk_hdr_t *h, const nwkCmd_t *cmd, u8 handle)
{
	(void)f;
	(void)h;
	(void)handle;
	if (cmd->cmdId == NWK_CMD_ROUTE_REPLY) {
		sent = *cmd;
		replies++;
	}
	return FALSE;
}

static void request(u16 originator, u8 id, u16 dst)
{
	static zb_buf_t buf;
	nwk_rx_t rx;
	nwkCmd_t cmd;

	memset(&rx, 0, sizeof rx);
	memset(&cmd, 0, sizeof cmd);
	rx.buf = &buf;
	rx.macSrc = 0x3333;
	rx.hdr.srcAddr = originator;
	rx.hdr.radius = 5;
	cmd.cmdId = NWK_CMD_ROUTE_REQUEST;
	cmd.rreq.routeReqId = id;
	cmd.rreq.dstAddr = dst;
	nwk_routeReqCmd(&rx, &cmd);
}

static void reply(u16 originator, u8 id, u16 responder)
{
	static zb_buf_t buf;
	nwk_rx_t rx;
	nwkCmd_t cmd;

	memset(&rx, 0, sizeof rx);
	memset(&cmd, 0, sizeof cmd);
	rx.buf = &buf;
	rx.macSrc = 0x3333;
	rx.hdr.radius = 5;
	cmd.cmdId = NWK_CMD_ROUTE_REPLY;
	cmd.rrep.originatorAddr = originator;
	cmd.rrep.responderAddr = responder;
	cmd.rrep.routeReqId = id;
	cmd.rrep.pathCost = 2;
	nwk_routeReplyCmd(&rx, &cmd);
}

int main(void)
{
	g_zbNwkCtx.joined = 1;
	g_zbNIB.nwkAddr = 0x1234;
	nwk_routeInit();

	/* A request for this device is answered. */
	request(0x4444, 9, 0x1234);
	CHECK(replies == 1 && sent.rrep.originatorAddr == 0x4444);
	CHECK(sent.rrep.routeReqId == 9 && sent.rrep.responderAddr == 0x1234);

	/* A reply to a relayed request goes on; one of another request does not. */
	request(0x6666, 7, 0x5555);
	reply(0x6666, 8, 0x5555);
	CHECK(replies == 1);
	reply(0x6666, 7, 0x5555);
	CHECK(replies == 2 && sent.rrep.originatorAddr == 0x6666 && sent.rrep.routeReqId == 7);
	return t_failed != 0;
}
