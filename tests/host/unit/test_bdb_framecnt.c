/* SOURCES: src/bdb/bdb_base.c
 * ROLE: router */
/* The counter advanced after a restart is stored in its NV record at once
 * (ss.md 4.3, bdb.md 3), or the next restart reuses nonces. */
#include "zbi.h"
#include "bdb.h"
#include "drv_nv.h"
#include "test.h"

zb_info_t g_zbInfo;
ss_info_base_t ss_ib;
aps_pib_attributes_t aps_ib;
bdb_ctx_t g_bdbCtx;
nwk_ctx_t g_zbNwkCtx;
zdo_attrCfg_t zdo_cfg_attributes;
void bdb_outgoingFrameCountUpdate(u8 repower);

static u32 stored = 100;

nv_sts_t nv_nwkFrameCountSaveToFlash(u32 frameCount)
{
	stored = frameCount;
	return NV_SUCC;
}

int main(void)
{
	ss_ib.outgoingFrameCounter = 100;
	bdb_outgoingFrameCountUpdate(1);
	CHECK(stored > 100);
	CHECK(stored == ss_ib.outgoingFrameCounter);
	return t_failed != 0;
}
