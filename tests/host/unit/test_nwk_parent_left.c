/* SOURCES: src/nwk/nwk_leave.c
 * ROLE: ed */
/* The parent announces that it leaves: the application gets a leave indication
 * without an address (R22 3.6.1.10.3). */
#include "zbi.h"
#include "nwk_int.h"
#include "test.h"

const addrExt_t g_zero_addr;
zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;

static tl_zb_normal_neighbor_entry_t parent;

tl_zb_normal_neighbor_entry_t *nwk_neTblGetByShortAddr(u16 addr)
{
	return &parent;
}

void tl_zbExtAddrByIdx(u16 idx, addrExt_t ext)
{
	memset(ext, 0x22, sizeof(addrExt_t));
}

int main(void)
{
	static zb_buf_t buf;
	nwk_rx_t rx;
	nwkCmd_t cmd;
	nlme_leave_ind_t ind;
	addrExt_t zero = {0};

	g_zbNwkCtx.joined = 1;
	parent.relationship = NEIGHBOR_IS_PARENT;
	memset(&rx, 0, sizeof rx);
	memset(&cmd, 0, sizeof cmd);
	rx.buf = &buf;
	nwk_leaveCmd(&rx, &cmd);
	memcpy(&ind, buf.buf, sizeof ind);
	CHECK(memcmp(ind.deviceAddr, zero, sizeof zero) == 0);
	return t_failed != 0;
}
