/* SOURCES: src/zdo/zdp_mgmt.c
 * ROLE: router */
/* An accepted Device_annce is offered to Green Power first; what it claims goes
 * no further (zdo.md 6.13). */
#include "zbi.h"
#include "zdo_int.h"
#include "dGP_stub.h"
#include "test.h"

aps_pib_attributes_t aps_ib;
zb_info_t g_zbInfo;
ss_info_base_t ss_ib;
nwk_ctx_t g_zbNwkCtx;
zdo_appIndCb_t *zdoAppIndCbLst;
const addrExt_t g_zero_addr;
const addrExt_t g_invalid_addr;

static int checked, added;
static bool claim = TRUE;

static bool check(u16 addr, addrExt_t ieee)
{
	(void)ieee;
	checked += addr == 0x0107;
	return claim;
}

gpDeviceAnnounceCheckCb_t g_gpDeviceAnnounceCheckCb = check;

zb_nwk_status_t tl_zbNwkAddrMapAdd(u16 shortAddr, addrExt_t extAddr, u16 *index)
{
	(void)shortAddr;
	(void)extAddr;
	(void)index;
	added++;
	return 0;
}

static void annce(void)
{
	static zb_buf_t buf;
	static u8 asdu[12] = {0, 0x07, 0x01};
	aps_data_ind_t *ind = (aps_data_ind_t *)buf.buf;

	memset(ind, 0, sizeof *ind);
	ind->asdu = asdu;
	ind->asduLength = sizeof asdu;
	zdo_deviceAnnounceIndicate(&buf);
}

int main(void)
{
	annce();
	CHECK(checked == 1 && added == 0);
	claim = FALSE;
	annce();
	CHECK(checked == 2 && added == 1);
	return t_failed != 0;
}
