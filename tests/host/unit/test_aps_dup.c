/* SOURCES: src/aps/aps_rx.c
 * ROLE: ed */
/* Repeated frames are recognised for a source without an address map entry too
 * (R22 2.2.8.4.2). */
#include "zbi.h"
#include "aps_int.h"
#include "test.h"

zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
aps_pib_attributes_t aps_ib;
tl_zb_addr_map_t g_nwkAddrMap;
u8 APS_ACK_EXPIRY = 2;
u8 APS_MAX_FRAME_RETRIES = 3;

int main(void)
{
	int i;

	CHECK(!aps_dupPending());
	CHECK(aps_duplicate_check(0x1111, 5) == 0);
	CHECK(aps_duplicate_check(0x2222, 5) == 0);
	CHECK(aps_duplicate_check(0x1111, 5) == 1);
	CHECK(aps_duplicate_check(0x2222, 5) == 1);
	CHECK(aps_duplicate_check(0x1111, 6) == 0);
	CHECK(aps_dupPending());
	for (i = 0; i < 7; i++) {
		aps_dupTick();
	}
	CHECK(!aps_dupPending());
	CHECK(aps_duplicate_check(0x1111, 6) == 0);
	return t_failed != 0;
}
