/* SOURCES:
 * ROLE: router */
/* A failed orphan response is reported with the orphan as source and its short
 * address as destination; a failed association response with our own address as
 * source (mac.md 11, 12). The source is included for its state. */
#include "../../../src/mac/mac_mlme.c"
#include "test.h"
#include "fake_timer.h"

zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
tl_zb_mac_ctx_t g_zbMacCtx;
mac_appIndCb_t *macAppIndCb;

static zb_buf_t buf;

int main(void)
{
	mac_mlme_orphan_resp_t *o = (mac_mlme_orphan_resp_t *)buf.buf;
	zb_mlme_associate_resp_t *a = (zb_mlme_associate_resp_t *)buf.buf;
	zb_mlme_comm_status_ind_t *c = (zb_mlme_comm_status_ind_t *)buf.buf;
	static const u8 child[8] = {1, 2, 3, 4, 5, 6, 7, 8};
	static const u8 own[8] = {9, 9, 9, 9, 9, 9, 9, 9};

	memcpy(g_zbMacPib.extAddress, own, 8);

	memcpy(o->orphanAddr, child, 8);
	o->shortAddr = 0x1234;
	o->associated = 1;
	reqReply(MAC_TXK_ORPHAN_RSP, &buf, MAC_STA_NO_ACK);
	CHECK(!memcmp(c->srcAddr.addr.extAddr, child, 8));
	CHECK(c->dstAddr.addr.shortAddr == 0x1234 && c->status == MAC_STA_NO_ACK && !c->isAssoc);

	memset(&buf, 0, sizeof buf);
	memcpy(a->devAddress, child, 8);
	reqReply(MAC_TXK_ASSOC_RSP, &buf, MAC_STA_NO_ACK);
	CHECK(!memcmp(c->srcAddr.addr.extAddr, own, 8));
	CHECK(!memcmp(c->dstAddr.addr.extAddr, child, 8) && c->isAssoc);
	return t_failed != 0;
}
