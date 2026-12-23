/* SOURCES: src/aps/aps_rx.c
 * ROLE: router */
/* A broadcast Transport-Key or Switch-Key reaches the security service; other
 * commands are accepted by unicast only (R22 4.4.3, 4.4.6). */
#include "zbi.h"
#include "aps_int.h"
#include "ss_if.h"
#include "test.h"

u8 APS_ACK_EXPIRY = 2;
u8 APS_MAX_FRAME_RETRIES = 3;

zb_info_t g_zbInfo;
tl_zb_addr_map_t g_nwkAddrMap;
nwk_ctx_t g_zbNwkCtx;

static int handled;

void ss_apsCmdHandle(zb_buf_t *buf, const ss_apsCmdInd_t *ind)
{
	(void)buf;
	(void)ind;
	handled++;
}

static int receive(u16 dst, u8 cmdId)
{
	static zb_buf_t buf;
	static u8 counter;
	nlde_data_ind_t nd;
	u8 *p = buf.buf + 64;

	memset(&buf, 0, sizeof buf);
	memset(&nd, 0, sizeof nd);
	p[0] = 0x01 | (dst >= 0xfff8 ? 0x08 : 0x00); /* command frame */
	p[1] = counter++;                            /* APS counter */
	p[2] = cmdId;
	nd.nsdu = p;
	nd.nsduLen = 8;
	nd.dstAddr = dst;
	nd.srcAddr = 0x0000;
	nd.securityUse = TRUE;
	memcpy(buf.buf, &nd, sizeof nd);
	handled = 0;
	aps_nwk_data_indication_cb(&buf);
	return handled;
}

int main(void)
{
	g_zbNIB.nwkAddr = 0x1234;
	g_zbNwkCtx.joined = 1;

	CHECK(receive(0x1234, 0x09) == 1);
	CHECK(receive(0xfffd, 0x05) == 1); /* Transport-Key */
	CHECK(receive(0xffff, 0x09) == 1); /* Switch-Key */
	CHECK(receive(0xfffd, 0x07) == 0); /* Remove-Device */
	CHECK(receive(0x4321, 0x09) == 0); /* someone else's */
	return t_failed != 0;
}
