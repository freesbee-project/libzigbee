/* SOURCES:
 * ROLE: router */
/* A scan changes the channel only after the frame on the air is complete. */
#include "../../../src/mac/mac_mlme.c"
#include "test.h"
#include "fake_timer.h"

zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
tl_zb_mac_ctx_t g_zbMacCtx;
mac_appIndCb_t *macAppIndCb;

static bool onAir = TRUE;
static int tuned;

bool mac_txInFlight(void)
{
	return onAir;
}

void tl_zbMacChannelSet(u8 chan)
{
	tuned++;
}

int main(void)
{
	static zb_buf_t buf;
	zb_mac_mlme_scan_req_t *r = (zb_mac_mlme_scan_req_t *)buf.buf;

	g_scanTimer.cb = flagTimerCb;
	g_scanTimer.data = &g_scan.dwellDone;
	r->scanChannels = 1ul << 15;
	r->scanType = ACTIVE_SCAN;
	r->scanDuration = 3;
	mac_scanReq(&buf);
	CHECK(tuned == 0 && g_scan.active);
	onAir = FALSE;
	t_expire(&g_scanTimer);
	g_scan.dwellDone = 0;
	scanDwellEnd();
	CHECK(tuned == 1 && g_scanTimer.period > 100);
	return t_failed != 0;
}
