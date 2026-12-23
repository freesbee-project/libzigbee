/* SOURCES: src/aps/aps_bind.c
 * ROLE: router */
/* The binding table survives a larger APS_BINDING_TABLE_SIZE, and the old
 * format is kept until the new one is written (aps.md 10.2, 10.4). */
#include "zbi.h"
#include "aps_int.h"
#include "test.h"

zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
aps_pib_attributes_t aps_ib;
tl_zb_addr_map_t g_nwkAddrMap;
aps_binding_entry_t g_apsBindingTbl[4];
u8 APS_BINDING_TABLE_SIZE = 4;

static aps_binding_entry_t stored[2];
static bool haveOld, writeFails;
static int removed;

nv_sts_t nv_flashSingleItemSizeGet(u8 id, u8 itemId, u16 *len)
{
	if (itemId == NV_ITEM_APS_BINDING_TABLE_V2 && !haveOld) {
		*len = sizeof stored;
		return NV_SUCC;
	}
	if (itemId == NV_ITEM_APS_BINDING_TABLE && haveOld) {
		*len = 4 + sizeof(aps_bind_tbl_t) + sizeof(boundTblMapList_t);
		return NV_SUCC;
	}
	return NV_ITEM_NOT_FOUND;
}

/* As the driver: the stored length must be a multiple of the asked one. */
nv_sts_t nv_flashReadNew(u8 single, u8 id, u8 itemId, u16 len, u8 *buf)
{
	if (itemId == NV_ITEM_APS_BINDING_TABLE && haveOld) {
		memset(buf, 0, len);
		return NV_SUCC;
	}
	if (itemId == NV_ITEM_APS_BINDING_TABLE_V2 && !haveOld && sizeof stored % len == 0) {
		memcpy(buf, stored, len);
		return NV_SUCC;
	}
	return NV_ITEM_NOT_FOUND;
}

nv_sts_t nv_flashWriteNew(u8 single, u16 id, u8 itemId, u16 len, u8 *buf)
{
	return writeFails ? NV_NOT_ENOUGH_SAPCE : NV_SUCC;
}

nv_sts_t nv_flashSingleItemRemove(u8 id, u8 itemId, u16 len)
{
	removed++;
	return NV_SUCC;
}

u8 *ev_buf_allocate(u16 size)
{
	static u32 pool[4][64];
	static int n;

	return (u8 *)pool[n++ & 3];
}

int main(void)
{
	stored[0].used = 1;
	stored[0].dstAddrMode = APS_SHORT_GROUPADDR_NOEP;
	stored[0].clusterId = 6;
	stored[1] = stored[0];
	stored[1].clusterId = 8;

	aps_bindInit();
	CHECK(g_apsBindingTbl[0].used && g_apsBindingTbl[1].clusterId == 8);
	CHECK(!g_apsBindingTbl[2].used);

	haveOld = TRUE;
	writeFails = TRUE;
	aps_bindInit();
	CHECK(removed == 0);
	writeFails = FALSE;
	aps_bindInit();
	CHECK(removed == 1);
	return t_failed != 0;
}
