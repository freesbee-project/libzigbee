/* SOURCES: src/ss/ss_cmd.c
 * ROLE: coordinator */
/* A factory new coordinator takes a pre-configured network key too (ss.md 4.1). */
#include "zbi.h"
#include "ss_int.h"
#include "test.h"

aps_pib_attributes_t aps_ib;
zb_info_t g_zbInfo;
ss_info_base_t ss_ib;
nwk_ctx_t g_zbNwkCtx;

static int stored;

void ss_nwkKeyStore(u8 *nwkKey)
{
	stored += nwkKey[0] == 0x42;
}

u8 is_device_factory_new(void)
{
	return 1;
}

int main(void)
{
	u8 key[16] = {0x42};

	zb_preConfigNwkKey(key, FALSE);
	CHECK(stored == 1 && aps_ib.aps_authenticated == 1);
	return t_failed != 0;
}
