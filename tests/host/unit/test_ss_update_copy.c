/* SOURCES: src/ss/ss_tc.c
 * ROLE: router */
/* With the global link key a router sends Update-Device twice: without APS
 * security and, 20 ms later, with it (ss.md 8.3). Not more often. */
#include "zbi.h"
#include "ss_int.h"
#include "test.h"
#include "fake_timer.h"

ss_info_base_t ss_ib;
aps_pib_attributes_t aps_ib;
zb_info_t g_zbInfo;
tl_zb_addr_map_t g_nwkAddrMap;
const addrExt_t g_zero_addr;

static int sent;

int main(void)
{
	u8 ext[8] = {1, 2, 3, 4, 5, 6, 7, 8};

	memset(ss_ib.trust_center_address, 0x22, 8);
	ss_ib.tcLinkKeyType = SS_GLOBAL_LINK_KEY;
	ss_childLeft(ext, 0x1234);
	CHECK(t_running() != NULL);
	if (t_running() != NULL) {
		t_expire(t_running());
	}
	CHECK(t_running() == NULL);
	return t_failed != 0;
}
