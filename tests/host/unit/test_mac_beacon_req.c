/* SOURCES:
 * ROLE: router */
/* A stand-alone beacon request that finds the command buffer busy is sent once
 * it is free. */
#include "../../../src/mac/mac_data.c"
#include "test.h"

zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
tl_zb_mac_ctx_t g_zbMacCtx;
mac_appIndCb_t *macAppIndCb;
aps_pib_attributes_t aps_ib;
sys_diagnostics_t g_sysDiags;
u8 NWK_NEIGHBORTBL_ADD_LQITHRESHOLD;

static bool busy = TRUE;
static int sent;

u8 mac_cmdSend(u16 fcf, u16 dstPan, u16 srcPan, const addr_t *dst, const u8 *payload, u8 len,
	       u8 kind, zb_buf_t *buf)
{
	if (busy) {
		return MAC_STA_TX_ACTIVE;
	}
	sent++;
	return MAC_SUCCESS;
}

int main(void)
{
	mac_beaconRequestSend();
	mac_dataPoll();
	CHECK(sent == 0);
	busy = FALSE;
	mac_dataPoll();
	mac_dataPoll();
	CHECK(sent == 1);
	return t_failed != 0;
}
