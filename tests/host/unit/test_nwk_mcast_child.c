/* SOURCES: src/nwk/nwk_rx.c src/nwk/nwk_hdr.c src/nwk/nwk_util.c
 * ROLE: router */
/* A group frame of our end device child that a neighbour relays back is no sign
 * that the child has moved (R22 3.6.2.3); a relayed unicast of it is. */
#include "zbi.h"
#include "nwk_int.h"
#include "test.h"

/* nwk_util.c walks it. */
tl_zb_neighbor_entry_t g_zb_neighborTbl;

bool NWK_HEADER_SRC_IEEE_INCLUDE = TRUE;
zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
ss_info_base_t ss_ib;
tl_zb_mac_ctx_t g_zbMacCtx;
sys_diagnostics_t g_sysDiags;
nwkDataIndCb_t nwk_dataIndCb;

static tl_zb_normal_neighbor_entry_t child;
static int purged;

tl_zb_normal_neighbor_entry_t *nwk_childGet(u16 addr)
{
	return addr == 0x2222 ? &child : NULL;
}

void nwk_neighborPurge(tl_zb_normal_neighbor_entry_t *e)
{
	(void)e;
	purged++;
}

static void receive(u16 fc, u16 dst)
{
	static zb_buf_t buf;
	static u8 frame[16];
	zb_mscp_data_ind_t ind;
	u8 n = 0;

	zbi_put16(frame, fc);
	zbi_put16(frame + 2, dst);
	zbi_put16(frame + 4, 0x2222);
	n = 6;
	frame[n++] = 5; /* radius */
	frame[n++] = 1; /* sequence number */
	if (fc & 0x0100) {
		frame[n++] = 0x01; /* member mode */
	}
	frame[n++] = 0xaa;
	memset(&ind, 0, sizeof ind);
	ind.msdu = frame;
	ind.msduLength = n;
	ind.dstPanId = 0x1a62;
	ind.srcAddr.addrMode = ZB_ADDR_16BIT_DEV_OR_BROADCAST;
	ind.srcAddr.addr.shortAddr = 0x3333;
	ind.dstAddr.addrMode = ZB_ADDR_16BIT_DEV_OR_BROADCAST;
	ind.dstAddr.addr.shortAddr = MAC_SHORT_ADDR_BROADCAST;
	memcpy(buf.buf, &ind, sizeof ind);
	tl_zbMacMcpsDataIndicationHandler(&buf);
}

int main(void)
{
	g_zbNwkCtx.joined = 1;
	g_zbNIB.nwkAddr = 0x1234;
	g_zbNIB.uniqueAddr = 1;
	child.deviceType = NWK_DEVICE_TYPE_ED;

	receive(0x0108, 0x0100);
	CHECK(purged == 0);
	receive(0x0008, 0x4444);
	CHECK(purged == 1);
	return t_failed != 0;
}
