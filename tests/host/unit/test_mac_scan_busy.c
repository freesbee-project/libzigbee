/* SOURCES:
 * ROLE: ed */
/* A scan started while the command buffer holds another frame, a poll for
 * instance, still sends its beacon request, and listens from its completion on.
 * The source is included for its state. */
#include "../../../src/mac/mac_mlme.c"
#include "test.h"
#include "fake_timer.h"

zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
tl_zb_mac_ctx_t g_zbMacCtx;

static int busy = 2, sent;

u8 mac_cmdSend(u16 fcf, u16 dstPan, u16 srcPan, const addr_t *dst, const u8 *payload, u8 len,
	       u8 kind, zb_buf_t *buf)
{
	if (busy > 0) {
		busy--;
		return MAC_STA_TX_ACTIVE;
	}
	sent++;
	return MAC_SUCCESS;
}

static void expire(void)
{
	t_expire(&g_scanTimer);
	g_scan.dwellDone = 0;
	scanDwellEnd();
}

int main(void)
{
	static zb_buf_t buf;
	mac_txFrame_t f = {0};
	zb_mac_mlme_scan_req_t *r = (zb_mac_mlme_scan_req_t *)buf.buf;

	g_scanTimer.cb = flagTimerCb;
	g_scanTimer.data = &g_scan.dwellDone;
	r->scanChannels = 1ul << 15;
	r->scanType = ACTIVE_SCAN;
	r->scanDuration = 3;
	mac_scanReq(&buf);
	CHECK(sent == 0 && g_scan.active);
	expire();
	CHECK(sent == 0 && g_scan.active);
	expire();
	CHECK(sent == 1 && g_scan.active);
	f.kind = MAC_TXK_BEACON_REQ;
	mac_mlmeTxDone(&f, MAC_SUCCESS);
	CHECK(g_scanTimer.period == 138); /* the full dwell */
	expire();
	CHECK(sent == 1 && !g_scan.active);
	return t_failed != 0;
}
