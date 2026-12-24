/* SOURCES: src/ss/ss_ib.c
 * ROLE: coordinator */
/* A counter past the limit is reported once: a new key does not lower it. */
#include "zbi.h"
#include "ss_int.h"
#include "test.h"

u16 TL_ZB_NWK_ADDR_MAP_SIZE;
aps_pib_attributes_t aps_ib;
nwk_ctx_t g_zbNwkCtx;
tl_zb_addr_map_t g_nwkAddrMap;
const u8 tcLinkKeyCentralDefault[16];
zdo_appIndCb_t *zdoAppIndCbLst;

static int told;

static void reached(void)
{
	told++;
}

int main(void)
{
	static zdo_appIndCb_t cb = {.ssTcFrameCntReachedCb = reached};
	u32 c;

	zdoAppIndCbLst = &cb;
	ss_tcFrameCntReached();
	ss_tcFrameCntReached();
	ss_ib.outgoingFrameCounter = 0x80000010ul;
	CHECK(ss_frameCounterTake(&c));
	CHECK(told == 1);
	return t_failed != 0;
}
