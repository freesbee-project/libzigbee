/* SOURCES: src/ss/ss_ib.c
 * ROLE: router */
/* Link key pairs are read from the active NV sector only: the other one keeps
 * what was valid before the last compaction, deleted keys included. A router
 * gets the incoming counter of the record, it keeps none in RAM (ss.md 4.2). */
#include "zbi.h"
#include "ss_int.h"
#include "drv_nv.h"
#include "test.h"

zb_info_t g_zbInfo;
u16 TL_ZB_NWK_ADDR_MAP_SIZE = 8;
aps_pib_attributes_t aps_ib;
nwk_ctx_t g_zbNwkCtx;
ss_info_base_t ss_ib;
tl_zb_addr_map_t g_nwkAddrMap;
const u8 tcLinkKeyCentralDefault[16];

static ss_dev_pair_set_t recs[MODULE_SECTOR_NUM];

nv_sts_t nv_flashReadByIndex(u8 id, u8 itemId, u8 opSect, u16 opIdx, u16 len, u8 *buf)
{
	if (opIdx != 0 || recs[opSect].used == 0) {
		return NV_ITEM_NOT_FOUND;
	}
	memcpy(buf, &recs[opSect], sizeof recs[0]);
	return NV_SUCC;
}

nv_sts_t nv_flashReadNew(u8 single, u8 id, u8 itemId, u16 len, u8 *buf)
{
	itemIfno_t *info = (itemIfno_t *)buf;

	if (single) {
		return NV_ITEM_NOT_FOUND;
	}
	info->opSect = 1;
	info->opIndex = 0;
	return NV_SUCC;
}

int main(void)
{
	static addrExt_t old = {1, 1, 1, 1, 1, 1, 1, 1};
	static addrExt_t now = {2, 2, 2, 2, 2, 2, 2, 2};
	ss_dev_pair_set_t got;

	ss_ib.devKeyPairNum = 1;
	recs[0].used = 1;
	memcpy(recs[0].device_address, old, 8);
	recs[1].used = 1;
	recs[0].keyAttr = SS_VERIFIED_KEY;
	recs[1].keyAttr = SS_VERIFIED_KEY;
	memcpy(recs[1].device_address, now, 8);

	recs[1].apsLinkKeyType = SS_UNIQUE_LINK_KEY;
	recs[1].incomingFrameCounter = 10;
	CHECK(ss_devKeyPairFind(now, &got) == SUCCESS);
	CHECK(got.incomingFrameCounter == 10);
	recs[1].incomingFrameCounter = 20;
	CHECK(ss_devKeyPairFind(now, &got) == SUCCESS);
	CHECK(got.incomingFrameCounter == 20);
	CHECK(ss_devKeyPairFind(old, &got) != SUCCESS);
	CHECK(ss_devKeyPairInfoGet() == 1);
	return t_failed != 0;
}
