/* SOURCES: src/ss/ss_ib.c src/nwk/nwk_addr_map.c
 * ROLE: coordinator */
/* The incoming counter of a unique pair outlives whatever happens to the
 * address record of its device: deletion, a short address taken over by another
 * device, a reset of the map (ss.md 4.2, R22 4.4.1.2). */
#include "zbi.h"
#include "ss_int.h"
#include "test.h"

u16 TL_ZB_NWK_ADDR_MAP_SIZE = 4;
aps_pib_attributes_t aps_ib;
nwk_ctx_t g_zbNwkCtx;
tl_zb_addr_map_t g_nwkAddrMap;
const u8 tcLinkKeyCentralDefault[16];
const addrExt_t g_zero_addr;
zdo_appIndCb_t *zdoAppIndCbLst;

static addrExt_t devA = {1}, devB = {2}, devC = {3};

static u16 idxOf(addrExt_t a)
{
	u16 i = 0xFFFF;

	(void)tl_idxByExtAddr(&i, a);
	return i;
}

int main(void)
{
	u16 ref, i;

	CHECK(tl_zbNwkAddrMapAdd(0x1111, devA, &ref) == NWK_STATUS_SUCCESS);
	ss_pairCounterSet(devA, 10);
	CHECK(ss_pairCounterGet(devA) == 10);

	tl_zbNwkAddrMapDelete(ref);
	CHECK(ss_pairCounterGet(devA) == 10);

	CHECK(tl_zbNwkAddrMapAdd(0x1111, devB, &ref) == NWK_STATUS_SUCCESS);
	CHECK(ss_pairCounterGet(devA) == 10);
	CHECK(ss_pairCounterGet(devB) == 0);

	tl_zbNwkAddrMapInit();
	CHECK(ss_pairCounterGet(devA) == 10);
	CHECK(ss_pairCounterGet(devB) == 0);

	/* A device without a record yet is tracked too. */
	ss_pairCounterSet(devC, 7);
	CHECK(ss_pairCounterGet(devC) == 7);
	ss_pairCounterSet(devC, 8);
	CHECK(ss_pairCounterGet(devC) == 8);

	/* Records of others never displace a record that holds a counter. */
	for (i = 0; i < 8; i++) {
		addrExt_t x = {0};

		x[0] = (u8)(0x40 + i);
		(void)tl_zbNwkAddrMapAdd((u16)(0x2000 + i), x, &ref);
	}
	CHECK(ss_pairCounterGet(devA) == 10);
	CHECK(ss_pairCounterGet(devC) == 8);

	/* The map is full: a device without a record has the value of its NV
	 * record, none here. */
	{
		addrExt_t d = {9};

		CHECK(idxOf(d) == 0xFFFF);
		ss_pairCounterSet(d, 30);
		CHECK(ss_pairCounterGet(d) == 0);
	}

	/* Forgetting a counter releases a record kept for it only, and the
	 * place starts without one. */
	i = idxOf(devC);
	nwk_pairCtrForget(devC);
	CHECK(idxOf(devC) == 0xFFFF);
	CHECK(tl_zbNwkAddrMapAdd(0x3333, devC, &ref) == NWK_STATUS_SUCCESS && ref == i);
	CHECK(ss_pairCounterGet(devC) == 0);

	/* A record in use for something else stays when its counter goes. */
	ss_pairCounterSet(devC, 5);
	nwk_pairCtrForget(devC);
	CHECK(idxOf(devC) == ref);
	return t_failed != 0;
}
