/* SOURCES: src/nwk/nwk_brc.c
 * ROLE: router */
/* A broadcast record holds its list of relaying neighbours in an event buffer,
 * which passiveAckAddr names and which goes with the record; without a buffer
 * there is no record, as with a full table. */
#include "zbi.h"
#include "nwk_int.h"
#include "test.h"

zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
ss_info_base_t ss_ib;
nwk_brcTransRecordEntry_t g_brcTransTab[8];
u8 NWK_BRC_TRANSTBL_SIZE = 8;
u32 NWK_BRC_JITTER = 4;
bool NWK_BRC_PASSIVE_ACK_ENABLE = TRUE;

static u16 list[TL_ZB_NEIGHBOR_TABLE_NUM];
static bool noBuffer;
static int held, confirmed;

u8 *ev_buf_allocate(u16 size)
{
	CHECK(size <= sizeof list);
	if (noBuffer) {
		return NULL;
	}
	held++;
	return (u8 *)list;
}

buf_sts_t ev_buf_free(u8 *p)
{
	CHECK(p == (u8 *)list);
	held--;
	return BUFFER_SUCC;
}

void nwk_dataConfirm(zb_buf_t *buf, u8 handle, u8 status)
{
	(void)buf;
	(void)handle;
	confirmed = status;
}

static bool receive(u8 seq)
{
	static zb_buf_t buf;
	static u8 payload[4];
	nwk_rx_t rx;

	memset(&rx, 0, sizeof rx);
	rx.buf = &buf;
	rx.macSrc = 0x3333;
	rx.payload = payload;
	rx.payloadLen = sizeof payload;
	rx.hdr.dstAddr = 0xfffd;
	rx.hdr.srcAddr = 0x2222;
	rx.hdr.seqNum = seq;
	rx.hdr.radius = 1;
	return nwk_brcReceive(&rx);
}

int main(void)
{
	static zb_buf_t buf;
	nwk_frame_t f;

	g_zbNwkCtx.joined = 1;
	g_zbNIB.nwkAddr = 0x1234;

	CHECK(receive(1));
	CHECK(held == 1 && g_brcTransTab[0].passiveAckAddr == list);
	nwk_brcClear();
	CHECK(held == 0);

	noBuffer = TRUE;
	CHECK(!receive(2));
	CHECK(!g_brcTransTab[0].used);

	memset(&f, 0, sizeof f);
	f.buf = &buf;
	f.hdr.srcAddr = 0x1234;
	f.hdr.dstAddr = 0xfffd;
	f.hdr.radius = 5;
	nwk_brcSend(&f);
	CHECK(confirmed == NWK_STATUS_BT_TABLE_FULL && !g_brcTransTab[0].used);
	return t_failed != 0;
}
