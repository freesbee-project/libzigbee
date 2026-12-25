/* SOURCES: src/nwk/nwk_util.c
 * ROLE: router */
/* The PAN ID report names every PAN heard, and a conflict that stays is
 * reported again (R22 3.6.1.13.1; nwk-join.md 11). The source is included for
 * its state. */
#include "../../../src/nwk/nwk_conflict.c"
#include "test.h"
#include "fake_timer.h"

/* nwk_util.c walks it. */
tl_zb_neighbor_entry_t g_zb_neighborTbl;

zb_info_t g_zbInfo;
const addrExt_t g_zero_addr;
zdo_appIndCb_t *zdoAppIndCbLst;
nwk_ctx_t g_zbNwkCtx;
ss_info_base_t ss_ib;

static int reports;
static u8 count;

bool nwk_cmdFrame(nwk_frame_t *f, const nwk_hdr_t *h, const nwkCmd_t *cmd, u8 handle)
{
	reports++;
	count = cmd->nwkReport.options.reportInfoCnt;
	return FALSE;
}

int main(void)
{
	static const u8 theirs[8] = {9, 9, 9, 9, 9, 9, 9, 9};

	g_zbNwkCtx.joined = 1;
	g_zbNIB.panId = 0x1111;
	g_zbNIB.extPANId[0] = 1;
	g_zbNIB.managerAddr = 0;
	g_zbNIB.nwkAddr = 0x2222;

	nwk_panIdBeacon(0x1111, theirs);
	nwk_panIdHeard(0x3333);
	nwk_panIdBeacon(0x1111, theirs);
	nwk_panIdHeard(0x4444);
	nwk_panIdHeard(0x3333);
	t_expire(t_running());
	CHECK(reports == 1 && count == 3);

	/* Held back for a while, then reported again. */
	nwk_panIdBeacon(0x1111, theirs);
	nwk_panIdBeacon(0x1111, theirs);
	CHECK(reports == 1);
	t_expire(t_running());
	nwk_panIdBeacon(0x1111, theirs);
	nwk_panIdBeacon(0x1111, theirs);
	t_expire(t_running());
	CHECK(reports == 2);

	/* No timer in the pool for the window: it starts with the next second,
	 * and the conflict is still reported. */
	nwk_conflictClear();
	t_poolFull = 1;
	g_zbNwkCtx.joined = 1;
	nwk_panIdBeacon(0x1111, theirs);
	nwk_panIdBeacon(0x1111, theirs);
	CHECK(t_running() == NULL);
	t_poolFull = 0;
	nwk_conflictSecondTick();
	CHECK(t_running() != NULL);
	nwk_panIdBeacon(0x1111, theirs);
	nwk_panIdBeacon(0x1111, theirs);
	t_expire(t_running());
	CHECK(reports == 3);
	return t_failed != 0;
}
