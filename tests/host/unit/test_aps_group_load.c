/* SOURCES: src/aps/aps.c
 * ROLE: router */
/* The group table read from NV survives aps_init (aps.md 3.2). */
#include "zbi.h"
#include "test.h"

u8 APS_FRAGMEMT_PAYLOAD_SIZE = 64;
u8 APS_INTERFRAME_DELAY = 50;
u8 APS_MAX_WINDOW_SIZE = 1;
u8 APS_TX_CACHE_TABLE_SIZE = 4;
aps_tx_cache_list_t aps_txCache_tbl[4];

aps_pib_attributes_t aps_ib;

static u16 group; /* stands for the table */
static u8 loadStatus;

void aps_groupTblReset(void)
{
	group = 0;
}

u8 aps_groupTblNvInit(void)
{
	if (loadStatus == NV_SUCC) {
		group = 7;
	} else {
		group = 9; /* what a failed read leaves behind */
	}
	return loadStatus;
}

int main(void)
{
	loadStatus = NV_SUCC;
	aps_init();
	CHECK(group == 7);
	loadStatus = NV_ITEM_NOT_FOUND;
	aps_init();
	CHECK(group == 0);
	return t_failed != 0;
}
