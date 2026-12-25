/* SOURCES: src/ss/ss_ib.c
 * ROLE: router */
/* A stored pair is present when its NV item is valid: existing builds write
 * octet 26, "in use", as 0 for pairs added before the device joins, from an
 * install code (ss.md 2.3). */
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

static ss_dev_pair_set_t recs[4];
static u8 valid[4];

nv_sts_t nv_flashReadByIndex(u8 id, u8 itemId, u8 opSect, u16 opIdx, u16 len, u8 *buf)
{
	if (opSect != 0 || opIdx >= 4 || !valid[opIdx]) {
		return NV_ITEM_NOT_FOUND;
	}
	memcpy(buf, &recs[opIdx], sizeof recs[0]);
	return NV_SUCC;
}

nv_sts_t nv_flashReadNew(u8 single, u8 id, u8 itemId, u16 len, u8 *buf)
{
	itemIfno_t *info = (itemIfno_t *)buf;

	if (single) {
		return NV_ITEM_NOT_FOUND;
	}
	info->opSect = 0;
	info->opIndex = 0;
	return NV_SUCC;
}

nv_sts_t nv_itemDeleteByIndex(u8 id, u8 itemId, u8 opSect, u16 opIdx)
{
	valid[opIdx] = 0;
	return NV_SUCC;
}

int main(void)
{
	static addrExt_t dev = {7, 7, 7, 7, 7, 7, 7, 7};
	addrExt_t list[2];
	ss_dev_pair_set_t got;
	u8 n = 0;

	valid[1] = 1;
	memcpy(recs[1].device_address, dev, 8);
	recs[1].apsLinkKeyType = SS_UNIQUE_LINK_KEY;
	recs[1].keyAttr = SS_UNVERIFIED_KEY;
	recs[1].linkKey[0] = 0xA5;
	recs[1].used = 0;

	CHECK(ss_devKeyPairInfoGet() == 1);
	CHECK(ss_devKeyPairFind(dev, &got) == SUCCESS);
	CHECK(got.linkKey[0] == 0xA5 && got.apsLinkKeyType == SS_UNIQUE_LINK_KEY);
	CHECK(ss_nodeMacAddrFromdevKeyPair(0, 2, &n, list) == 1);
	CHECK(n == 1 && list[0][0] == 7);
	CHECK(ss_devKeyPairDelete(dev) == SUCCESS);
	CHECK(ss_devKeyPairFind(dev, &got) != SUCCESS);
	CHECK(ss_devKeyPairInfoGet() == 0);
	return t_failed != 0;
}
