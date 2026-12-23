/* SOURCES: src/zdo/zdp_client.c
 * ROLE: ed */
/* A NWK_addr_rsp on an end device releases the frames APS holds and enters the
 * pair into the address map (aps.md 4.3). The open dispatcher gives an end
 * device only zdp_cb_process. */
#include "zbi.h"
#include "aps_if.h"
#include "test.h"

zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;

static int released, mapped;
static u16 mappedShort;

bool aps_nwkAddrRspReceived(const u8 *zdp, u8 len)
{
	released++;
	return TRUE;
}

zb_nwk_status_t tl_zbNwkAddrMapAdd(u16 shortAddr, addrExt_t extAddr, u16 *index)
{
	mapped++;
	mappedShort = shortAddr;
	return (zb_nwk_status_t)0;
}

int main(void)
{
	/* sequence, status, IEEE address, NWK address */
	u8 rsp[12] = {5, 0, 1, 2, 3, 4, 5, 6, 7, 8, 0x34, 0x12};
	zdo_zdpDataInd_t ind;

	memset(&ind, 0, sizeof ind);
	ind.zpdu = rsp;
	ind.length = sizeof rsp;
	ind.clusterId = NWK_ADDR_RSP_CLID;
	ind.seq_num = 5;
	zdp_cb_process(5, &ind);
	CHECK(released == 1);
	CHECK(mapped == 1 && mappedShort == 0x1234);

	rsp[1] = 0x81; /* device not found */
	zdp_cb_process(5, &ind);
	CHECK(mapped == 1);
	return t_failed != 0;
}
