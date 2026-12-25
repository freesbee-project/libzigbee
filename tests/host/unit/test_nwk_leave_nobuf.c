/* SOURCES: src/nwk/nwk_leave.c
 * ROLE: ed */
/* A leave whose confirm cannot be awaited, for want of a buffer, is refused at
 * once (nwk-join.md 8.1). */
#include "zbi.h"
#include "nwk_int.h"
#include "test.h"

const addrExt_t g_zero_addr;
zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;

u8 *ev_buf_allocate(u16 size)
{
	(void)size;
	return NULL;
}

int main(void)
{
	static zb_buf_t buf;
	nlme_leave_cnf_t cnf;

	g_zbNwkCtx.joined = 1;
	tl_zbNwkNlmeLeaveRequestHandler(&buf); /* all zero: the own leave */
	memcpy(&cnf, buf.buf, sizeof cnf);
	CHECK(cnf.status == MAC_STA_NO_RESOURCES);
	return t_failed != 0;
}
