/* SOURCES:
 * ROLE: ed */
/* A newly agreed timeout changes the keepalive period (R22 3.6.10.3). The
 * source is included for its state. */
#include "../../../src/nwk/nwk_enddev.c"
#include "test.h"
#include "fake_timer.h"

bool AUTO_QUICK_DATA_POLL_ENABLE;
u32 AUTO_QUICK_DATA_POLL_INTERVAL;
u8 AUTO_QUICK_DATA_POLL_TIMES;
zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;

static void answer(u8 asked)
{
	static zb_buf_t buf;
	nwk_rx_t rx;
	nwkCmd_t cmd;

	memset(&rx, 0, sizeof rx);
	memset(&cmd, 0, sizeof cmd);
	rx.buf = &buf;
	rx.macSrc = parentShort();
	cmd.endDevTimeoutRsp.parentInfo = MAC_DATA_POLL_KEEPALIVE_BIT;
	sentEnum = asked;
	nwk_edTimeoutRspCmd(&rx, &cmd);
}

int main(void)
{
	u32 first;

	answer(8);
	first = kaTimer.period;
	CHECK(ev_timer_exist(&kaTimer) && first == kaPeriodMs(8));
	answer(2);
	CHECK(ev_timer_exist(&kaTimer) && kaTimer.period == kaPeriodMs(2));
	CHECK(kaTimer.period < first);
	return t_failed != 0;
}
