/* SOURCES: src/nwk/nwk_util.c
 * ROLE: router */
/* What a device holds after each of the three ways to find a parent:
 * association, orphan join, NWK rejoin (nwk-join.md 3). */
#include "../../../src/nwk/nwk_join.c"
#include "test.h"

int snprintf(char *, __SIZE_TYPE__, const char *, ...);

tl_zb_neighbor_entry_t g_zb_neighborTbl;
u8 NWK_NEIGHBORTBL_ADD_LQITHRESHOLD;
bool PRE_PARENT_FIRST_WHEN_REJOIN;
tl_zb_mac_ctx_t g_zbMacCtx;
zb_info_t g_zbInfo;
const addrExt_t g_zero_addr;
nwk_ctx_t g_zbNwkCtx;
ss_info_base_t ss_ib;

static char log_[1024];
static int len_;
#define LOG(...) (len_ += snprintf(log_ + len_, sizeof log_ - len_, __VA_ARGS__))

static tl_zb_normal_neighbor_entry_t parent;
static u16 parentShort;
static bool haveParent;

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

tl_zb_normal_neighbor_entry_t *tl_zbNeighborTableSearchFromAddr(u16 a, addrExt_t e, u16 *i)
{
	return NULL;
}

zb_nwk_status_t tl_zbNwkAddrMapAdd(u16 shortAddr, addrExt_t ext, u16 *idx)
{
	LOG("map %04x %02x ", shortAddr, ext[0]);
	*idx = 3;
	return NWK_STATUS_SUCCESS;
}

tl_zb_normal_neighbor_entry_t *tl_zbNeighborTableUpdate(tl_zb_normal_neighbor_entry_t *e, u8 a)
{
	LOG("add t%u l%u d%u i%u r%u rx%u ", e->deviceType, e->lqi, e->depth, e->addrmapIdx,
	    e->relationship, e->rxOnWhileIdle);
	/* The table points the MAC at its parent, as the real one may. */
	g_zbMacPib.coordShortAddress = 0xeeee;
	memset(g_zbMacPib.coordExtAddress, 0xee, 8);
	parent = *e;
	return &parent;
}

void tl_zbNeighborTableDelete(tl_zb_normal_neighbor_entry_t *e)
{
	LOG("del ");
}

tl_zb_normal_neighbor_entry_t *nwk_parentGet(void)
{
	return haveParent ? &parent : NULL;
}

u16 tl_zbshortAddrByIdx(u16 idx)
{
	return parentShort;
}

u8 nwk_linkCost(const tl_zb_normal_neighbor_entry_t *e)
{
	return 1;
}

void tl_zbMacChannelSet(u8 ch)
{
	LOG("ch%u ", ch);
}

u8 tl_zbTaskPost(tl_zb_callback_t func, void *arg)
{
	nlme_join_cnf_t c;

	memcpy(&c, ((zb_buf_t *)arg)->buf, sizeof c);
	CHECK(func == zdo_nlmeJoinCnf);
	LOG("cnf %u %04x ch%u %02x ", c.status, c.nwkAddr, c.activeChannel, c.extPANId[0]);
	return ZB_RET_OK;
}

u8 zb_buf_free(zb_buf_t *b)
{
	return 0;
}

void ev_unon_timer(ev_timer_event_t *e)
{
}

/* The pool of timers: full, or one slot. */
static bool poolFull;
static ev_timer_event_t slot;
static bool slotTaken;

ev_timer_event_t *ev_timer_taskPost(ev_timer_callback_t cb, void *arg, u32 ms)
{
	if (poolFull) {
		return NULL;
	}
	slot.period = ms;
	slotTaken = TRUE;
	return &slot;
}

static tl_zb_addition_neighbor_entry_t cand;
static zb_buf_t req, in;

static void start(u8 method, u16 oldParent)
{
	memset(&g_zbInfo, 0, sizeof g_zbInfo);
	memset(&g_zbNwkCtx, 0, sizeof g_zbNwkCtx);
	memset(&g_join, 0, sizeof g_join);
	memset(&parent, 0, sizeof parent);
	parent.depth = 2;
	haveParent = oldParent != 0;
	parentShort = oldParent;
	g_zbNIB.maxDepth = 15;
	g_zbMacPib.rxOnWhenIdle = 1;
	g_join.buf = &req;
	g_join.active = TRUE;
	g_join.method = method;
	g_join.cand = &cand;
	g_zbNwkCtx.state =
		method == NLME_REJOIN_METHOD_ASSOCIATION ? NLME_STATE_IDLE : NLME_STATE_REJOIN;
}

static void state(void)
{
	LOG("| nib %04x %04x d%u u%u %02x mac %04x %04x c%04x %02x chg%u st%u u%u ",
	    g_zbNIB.nwkAddr, g_zbNIB.panId, g_zbNIB.depth, g_zbNIB.updateId, g_zbNIB.extPANId[0],
	    g_zbMacPib.shortAddress, g_zbMacPib.panId, g_zbMacPib.coordShortAddress,
	    g_zbMacPib.coordExtAddress[0], g_zbNwkCtx.parentIsChanged, g_zbNwkCtx.state,
	    g_zbNwkCtx.user_state);
}

int main(void)
{
	zb_mlme_associate_conf_t c;
	nwk_rx_t rx;
	nwkCmd_t cmd;

	cand.shortAddr = 0x1000;
	cand.panId = 0x2222;
	cand.logicChannel = 15;
	cand.depth = 1;
	cand.nwkUpdateId = 9;
	cand.lqi = 200;
	cand.deviceType = 1;
	cand.addrMode = ADDR_MODE_EXT;
	memset(cand.extAddr, 0x44, 8);
	memset(cand.extPanId, 0x55, 8);

	/* Association: PAN values were set before the request. */
	start(NLME_REJOIN_METHOD_ASSOCIATION, 0);
	ownPanSet(cand.panId);
	memcpy(g_zbNIB.extPANId, cand.extPanId, 8);
	memset(&c, 0, sizeof c);
	c.shortAddress = 0x3333;
	memset(c.parentAddress, 0x44, 8);
	assocSucceeded(&c);
	state();
	CHECK(saw("map 1000 44 add t1 l200 d1 i3 r0 rx1 cnf 0 3333 ch15 55 "
		  "| nib 3333 2222 d2 u9 55 mac 3333 2222 c1000 44 chg0 st0 u1 "));

	/* Rejoin through another parent. */
	start(NLME_REJOIN_METHOD_REJOIN, 0x7777);
	memset(&rx, 0, sizeof rx);
	memset(&cmd, 0, sizeof cmd);
	rx.buf = &in;
	rx.macSrc = cand.shortAddr;
	rx.hdr.frameControl.srcIEEEAddr = 1;
	rx.hdr.frameControl.dstIEEEAddr = 1;
	memset(rx.hdr.srcIeeeAddr, 0x44, 8);
	cmd.rejoinRsp.nwkAddr = 0x3334;
	rejoinRspSolicited(&rx, &cmd);
	state();
	CHECK(saw("del map 1000 44 add t1 l200 d1 i3 r0 rx1 map 3334 00 cnf 0 3334 ch15 55 "
		  "| nib 3334 2222 d2 u9 55 mac 3334 2222 c1000 44 chg1 st0 u1 "));

	/* Orphan: the parent answered, the same one. */
	start(NLME_REJOIN_METHOD_DIRECT, 0x1000);
	g_join.chans = 1ul << 20;
	g_zbMacPib.panId = 0x2222;
	g_zbMacPib.shortAddress = 0x3335;
	g_zbMacPib.coordShortAddress = 0x1000;
	memset(g_zbMacPib.coordExtAddress, 0x44, 8);
	orphanDone(MAC_SUCCESS, 0);
	state();
	CHECK(saw("ch20 map 1000 44 add t1 l0 d2 i3 r0 rx1 cnf 0 3335 ch20 00 "
		  "| nib 3335 2222 d0 u0 00 mac 3335 2222 c1000 44 chg0 st0 u0 "));

	/* No timer in the pool for the response wait: the tick starts it, so
	 * the wait ends. */
	start(NLME_REJOIN_METHOD_REJOIN, 0x7777);
	poolFull = TRUE;
	waitTimerStart(500, 0);
	g_join.phase = JP_RSP_WAIT;
	nwk_joinSecondTick();
	CHECK(!slotTaken);
	poolFull = FALSE;
	nwk_joinSecondTick();
	CHECK(slotTaken);
	return t_failed != 0;
}
