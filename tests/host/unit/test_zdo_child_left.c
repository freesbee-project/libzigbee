/* SOURCES: src/zdo/zdo_leave.c
 * ROLE: router */
/* The Trust Center hears of the leave of an own child, not of a neighbour
 * (R22 4.6.3.6). */
#include "zbi.h"
#include "zdo_int.h"
#include "test.h"

aps_pib_attributes_t aps_ib;
zb_info_t g_zbInfo;
ss_info_base_t ss_ib;
nwk_ctx_t g_zbNwkCtx;
tl_zb_mac_ctx_t g_zbMacCtx;
zdo_attrCfg_t zdo_cfg_attributes;
zdo_appIndCb_t *zdoAppIndCbLst;
zdo_touchLinkCb_t *zdoTouchLinkCb;
const addrExt_t g_zero_addr;

static tl_zb_normal_neighbor_entry_t nbr;
static int reported;

tl_zb_normal_neighbor_entry_t *nwk_neTblGetByExtAddr(addrExt_t ext)
{
	(void)ext;
	return &nbr;
}

u8 tl_zbShortAddrByExtAddr(u16 *shortAddr, addrExt_t extAddr, u16 *idx)
{
	(void)extAddr;
	*shortAddr = 0x1111;
	*idx = 0;
	return 0;
}

void ss_childLeft(const u8 *extAddr, u16 shortAddr)
{
	(void)extAddr;
	(void)shortAddr;
	reported++;
}

static void indicate(void)
{
	static zb_buf_t buf;
	nlme_leave_ind_t ind;

	memset(&ind, 0, sizeof ind);
	memset(ind.deviceAddr, 0x22, sizeof ind.deviceAddr);
	memcpy(buf.buf, &ind, sizeof ind);
	zdo_nlmeLeaveInd(&buf);
}

int main(void)
{
	nbr.relationship = NEIGHBOR_IS_SIBLING;
	indicate();
	CHECK(reported == 0);
	nbr.relationship = NEIGHBOR_IS_CHILD;
	indicate();
	CHECK(reported == 1);
	return t_failed != 0;
}
