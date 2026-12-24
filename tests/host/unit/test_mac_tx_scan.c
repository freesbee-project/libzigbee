/* SOURCES:
 * ROLE: router */
/* While a scan runs only the frames of the MAC's own buffer are sent, and they
 * find room in a full queue (802.15.4 7.5.2.1); a retransmission starts after a
 * random backoff (7.5.6.4.3). The source is included for its state. */
#include "mac_int.h"
#include "drv_hw.h"
#include "drv_timer.h"
#define clock_time() 0u /* a hardware register */
#include "../../../src/mac/mac_tx.c"
#include "test.h"

zb_info_t g_zbInfo;
tl_zb_mac_ctx_t g_zbMacCtx;
sys_diagnostics_t g_sysDiags;
u8 MAC_TX_QUEUE_SIZE = 4;
tx_data_queue g_txQueue[4];
volatile u8 rf_busyFlag;

static bool scanning;
static int assessed, delays;
static u8 *sent;

bool mac_mlmeScanning(void)
{
	return scanning;
}

u8 rf_performCCA(void)
{
	assessed++;
	return PHY_CCA_IDLE;
}

hw_timer_sts_t drv_hwTmr_set(u8 tmrIdx, u32 t_us, timerCb_t func, void *arg)
{
	delays++;
	return HW_TIMER_SUCC;
}

void rf802154_tx_ready(u8 *buf, u8 len)
{
	sent = buf;
}

static u8 enqueue(u8 *frame)
{
	mac_txFrame_t f;

	memset(&f, 0, sizeof f);
	f.frame = frame;
	f.len = 10;
	return mac_txEnqueue(&f);
}

int main(void)
{
	static zb_buf_t own;
	static u8 a[16], b[16], c[16], d[16];

	g_zbMacCtx.txRawDataBuf = (void *)&own;
	g_zbMacPib.minBe = 3;
	g_zbMacPib.maxBe = 5;
	g_zbMacPib.frameRetryNum = 3;

	scanning = TRUE;
	CHECK(enqueue(a) == MAC_SUCCESS);
	CHECK(enqueue(b) == MAC_SUCCESS);
	CHECK(enqueue(c) == MAC_SUCCESS);
	CHECK(enqueue(d) == MAC_STA_NO_RESOURCES);
	mac_trigger_tx(NULL);
	CHECK(sent == NULL && !mac_txInFlight());
	CHECK(enqueue(own.buf) == MAC_SUCCESS);
	mac_trigger_tx(NULL);
	CHECK(sent == own.buf && mac_txInFlight() && assessed == 1 && delays == 0);

	/* The retransmission waits before its assessment. */
	s_tx.fail = MAC_TXF_NOACK;
	s_tx.state = MAC_TX_RETRY;
	mac_txAttemptFailed();
	CHECK(assessed == 1 && delays == 1);

	s_tx.state = MAC_TX_IDLE;
	s_tx.txHead++;
	scanning = FALSE;
	mac_trigger_tx(NULL);
	CHECK(sent == a);
	return t_failed != 0;
}
