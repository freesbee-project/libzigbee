/* SOURCES: src/ss/ss_ib.c src/nwk/nwk_addr_map.c
 * ROLE: coordinator */
/* Devices with a unique pair that come and go do not fill the address map: once
 * the key is deleted the record kept for its counter is released (ss.md 4.2). */
#include "zbi.h"
#include "ss_int.h"
#include "drv_nv.h"
#include "test.h"

u16 TL_ZB_NWK_ADDR_MAP_SIZE = 4;
aps_pib_attributes_t aps_ib;
nwk_ctx_t g_zbNwkCtx;
zb_info_t g_zbInfo;
tl_zb_addr_map_t g_nwkAddrMap;
const u8 tcLinkKeyCentralDefault[16];
const addrExt_t g_zero_addr;
zdo_appIndCb_t *zdoAppIndCbLst;

static ss_dev_pair_set_t recs[8];
static u8 valid[8];

nv_sts_t nv_flashReadByIndex(u8 id, u8 itemId, u8 opSect, u16 opIdx, u16 len, u8 *buf)
{
	if (opSect != 0 || opIdx >= 8 || !valid[opIdx]) {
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

nv_sts_t nv_flashWriteNew(u8 single, u16 id, u8 itemId, u16 len, u8 *buf)
{
	int i;

	for (i = 0; i < 8; i++) {
		if (!valid[i]) {
			memcpy(&recs[i], buf, sizeof recs[0]);
			valid[i] = 1;
			return NV_SUCC;
		}
	}
	return NV_NOT_ENOUGH_SAPCE;
}

nv_sts_t nv_itemDeleteByIndex(u8 id, u8 itemId, u8 opSect, u16 opIdx)
{
	valid[opIdx] = 0;
	return NV_SUCC;
}

static void save(u8 *ext)
{
	ss_dev_pair_set_t p;

	memset(&p, 0, sizeof p);
	memcpy(p.device_address, ext, 8);
	p.apsLinkKeyType = SS_UNIQUE_LINK_KEY;
	p.keyAttr = SS_VERIFIED_KEY;
	ss_devKeyPairSave(&p);
}

int main(void)
{
	u16 i, ref;

	for (i = 0; i < 40; i++) {
		addrExt_t dev = {0x10};
		u8 way = (u8)(i % 4);

		dev[1] = (u8)i;
		if (way != 3) {
			/* The device joins. Way 3: an install code only. */
			CHECK(tl_zbNwkAddrMapAdd((u16)(0x1000 + i), dev, &ref) ==
			      NWK_STATUS_SUCCESS);
		}
		save(dev);
		CHECK(ss_pairCounterSet(dev, 5));
		/* A new key: the old pair is deleted, the new one saved. */
		CHECK(ss_devKeyPairDelete(dev) == NV_SUCC);
		save(dev);

		if (way == 0) {
			/* The key first, as zdo_nlmeForgetDev does. */
			CHECK(ss_devKeyPairDelete(dev) == NV_SUCC);
			tl_zbNwkAddrMapDelete(ref);
		} else if (way == 1) {
			/* The address first: ageing, then the leave. */
			tl_zbNwkAddrMapDelete(ref);
			CHECK(ss_devKeyPairDelete(dev) == NV_SUCC);
		} else if (way == 2) {
			/* Away, back again, and gone. */
			tl_zbNwkAddrMapDelete(ref);
			CHECK(tl_zbNwkAddrMapAdd((u16)(0x2000 + i), dev, &ref) ==
			      NWK_STATUS_SUCCESS);
			CHECK(ss_devKeyPairDelete(dev) == NV_SUCC);
			tl_zbNwkAddrMapDelete(ref);
		} else {
			CHECK(ss_devKeyPairDelete(dev) == NV_SUCC);
		}
		CHECK(g_nwkAddrMap.validNum == 0 && ss_devKeyPairInfoGet() == 0);
		if (t_failed) {
			__builtin_printf("round %u\n", i);
			break;
		}
	}
	return t_failed != 0;
}
