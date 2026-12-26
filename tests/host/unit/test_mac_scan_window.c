/* SOURCES:
 * ROLE: router */
/* An active or orphan scan listens on a channel from the end of the
 * transmission of its request, and reaches its confirm when the request fails
 * or never completes. The source is included for its state. */
#include "../../../src/mac/mac_mlme.c"
#include "test.h"
#include "fake_timer.h"

zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
tl_zb_mac_ctx_t g_zbMacCtx;
mac_appIndCb_t *macAppIndCb;

#define DWELL_MS 138 /* scanDuration 3 */

static zb_buf_t buf;
static int sent, confirms, tuned;
static bool busy, onAir;

u8 mac_cmdSend(u16 fcf, u16 dstPan, u16 srcPan, const addr_t *dst, const u8 *payload, u8 len,
	       u8 kind, zb_buf_t *b)
{
	if (busy) {
		return MAC_STA_TX_ACTIVE;
	}
	sent++;
	return MAC_SUCCESS;
}

bool mac_txInFlight(void)
{
	return onAir;
}

void tl_zbMacChannelSet(u8 chan)
{
	tuned++;
}

u8 tl_zbPrimitivePost(u8 q, u8 primitive, void *p)
{
	confirms += primitive == MAC_MLME_SCAN_CNF;
	return ZB_RET_OK;
}

static void scan(u8 type, u32 channels)
{
	zb_mac_mlme_scan_req_t *r = (zb_mac_mlme_scan_req_t *)buf.buf;

	memset(&buf, 0, sizeof(buf));
	r->scanChannels = channels;
	r->scanType = type;
	r->scanDuration = 3;
	sent = confirms = tuned = 0;
	mac_scanReq(&buf);
}

static void expire(void)
{
	t_expire(&g_scanTimer);
	mac_mlmePoll();
}

static void txDone(u8 kind, u8 status)
{
	mac_txFrame_t f;

	memset(&f, 0, sizeof(f));
	f.kind = kind;
	mac_mlmeTxDone(&f, status);
}

static u8 confirmStatus(void)
{
	return buf.buf[__builtin_offsetof(zb_mac_mlme_scan_conf_t, status)];
}

int main(void)
{
	static const u8 results[] = {MAC_SUCCESS, MAC_STA_CHANNEL_ACCESS_FAILURE, MAC_TX_ABORTED};
	int i;

	mac_mlmeInit();
	g_zbMacPib.respWaitTime = 32;

	/* The dwell starts with the completion, whatever its result. */
	for (i = 0; i < 3; i++) {
		scan(ACTIVE_SCAN, 1ul << 15);
		CHECK(sent == 1 && g_scanTimer.period == SCAN_REQ_GUARD_MS);
		txDone(MAC_TXK_BEACON_REQ, results[i]);
		CHECK(g_scanTimer.period == DWELL_MS && confirms == 0);
		expire();
		CHECK(confirms == 1 && !g_scan.active && confirmStatus() == MAC_STA_NO_BEACON);
	}

	/* The same for an orphan notification. */
	scan(ORPHAN_SCAN, 1ul << 15);
	txDone(MAC_TXK_ORPHAN_REQ, MAC_SUCCESS);
	CHECK(g_scanTimer.period == 491);
	expire();
	CHECK(confirms == 1 && !g_scan.active);

	/* No completion: the dwell starts when the guard expires, and a late
	 * completion does not start it again. */
	scan(ACTIVE_SCAN, 1ul << 15);
	expire();
	CHECK(g_scan.active && g_scanTimer.period == DWELL_MS);
	g_scanTimer.period = 1;
	txDone(MAC_TXK_BEACON_REQ, MAC_SUCCESS);
	CHECK(g_scanTimer.period == 1);
	expire();
	CHECK(confirms == 1 && !g_scan.active);

	/* The guard and the completion in one pass: a full dwell follows. */
	scan(ACTIVE_SCAN, 1ul << 15);
	t_expire(&g_scanTimer);
	txDone(MAC_TXK_BEACON_REQ, MAC_SUCCESS);
	mac_mlmePoll();
	CHECK(g_scan.active && g_scanTimer.period == DWELL_MS);
	expire();
	CHECK(confirms == 1);

	/* The completion of an earlier beacon request does not start the dwell
	 * of a request that is not queued yet. */
	busy = TRUE;
	scan(ACTIVE_SCAN, 1ul << 15);
	txDone(MAC_TXK_BEACON_REQ, MAC_SUCCESS);
	CHECK(g_scanTimer.period == SCAN_REQ_RETRY_MS);
	busy = FALSE;
	expire();
	CHECK(sent == 1 && g_scanTimer.period == SCAN_REQ_GUARD_MS);
	txDone(MAC_TXK_BEACON_REQ, MAC_SUCCESS);
	expire();
	CHECK(confirms == 1);

	/* A transmitter that never completes: every channel is left and the
	 * scan ends. */
	scan(ACTIVE_SCAN, (1ul << 15) | (1ul << 20));
	onAir = TRUE;
	busy = TRUE;
	for (i = 0; i < 5000 && g_scan.active; i++) {
		expire();
	}
	CHECK(confirms == 1 && tuned >= 2 && !g_scan.active);
	return t_failed != 0;
}
