/* SOURCES: src/nwk/nwk_pend.c src/common/zb_buffer.c
 * ROLE: router */
/* Frames that wait for a route, as seen from outside (nwk-routing.md 4.6). */
#include "zbi.h"
#include "nwk_int.h"
#include "test.h"

int snprintf(char *, __SIZE_TYPE__, const char *, ...);

u8 ZB_BUF_POOL_SIZE = ZB_BUF_POOL_NUM;
u8 RX_ZBBUF_OFFSET;
zb_buf_pool_t g_mPool;
zb_info_t g_zbInfo;
tl_zb_mac_ctx_t g_zbMacCtx;
sys_diagnostics_t g_sysDiags;

static char log_[2048];
static int len_;
#define LOG(...) (len_ += snprintf(log_ + len_, sizeof log_ - len_, __VA_ARGS__))

static bool saw(const char *s)
{
	bool r = strcmp(log_, s) == 0;

	if (!r) {
		__builtin_printf("trace: %s\nwanted: %s\n", log_, s);
	}
	len_ = 0;
	log_[0] = 0;
	return r;
}

u8 sys_exceptionPost(u16 line, u8 evt)
{
	LOG("exc %u ", evt);
	return 0;
}

static u16 requeue; /* this destination is queued again once */

void nwk_unicastSend(nwk_frame_t *f, bool relayed, u16 macSrc)
{
	u8 i;

	/* The sender writes its headers over the start of the buffer. */
	LOG("send %04x from %04x h%u s%u r%u m%04x ", f->hdr.dstAddr, f->hdr.srcAddr, f->handle,
	    f->hdr.seqNum, relayed, macSrc);
	for (i = 0; i < f->len; i++) {
		LOG("%02x", f->payload[i]);
	}
	LOG(" ");
	CHECK(f->payload >= f->buf->buf && f->payload + f->len <= f->buf->buf + ZB_BUF_SIZE - 4);
	CHECK(f->flags == 1 && f->hdr.radius == 9 && f->hdr.dstIeeeAddr[7] == 0x77);
	if (f->hdr.dstAddr == requeue) {
		requeue = 0;
		CHECK(nwk_pendAdd(f, relayed, macSrc));
		return;
	}
	zb_buf_free(f->buf);
}

void nwk_txDone(zb_buf_t *buf, u8 handle, u8 status, u16 nwkDst, u16 macDst, bool own)
{
	LOG("done %04x h%u st%u own%u ", nwkDst, handle, status, own);
	zb_buf_free(buf);
}

void nwk_statusSend(u16 dst, u8 status, u16 addr)
{
	LOG("status %04x st%u %04x ", dst, status, addr);
}

/* A frame of len octets for dst whose payload starts at offset ofs. */
static bool add(u16 dst, u8 seq, u8 len, u8 ofs, bool relayed)
{
	nwk_frame_t f;
	bool ok;
	u8 i;

	memset(&f, 0, sizeof f);
	f.buf = zb_buf_allocate();
	f.payload = f.buf->buf + ofs;
	f.len = len;
	for (i = 0; i < len; i++) {
		f.payload[i] = (u8)(seq + i);
	}
	f.handle = seq;
	f.flags = 1;
	f.hdr.dstAddr = dst;
	f.hdr.srcAddr = (u16)(0x1000 + seq);
	f.hdr.radius = 9;
	f.hdr.seqNum = seq;
	f.hdr.dstIeeeAddr[7] = 0x77;
	ok = nwk_pendAdd(&f, relayed, (u16)(0x2000 + seq));
	if (!ok) {
		zb_buf_free(f.buf);
	}
	return ok;
}

int main(void)
{
	int i;

	tl_zbBufferInit();

	/* A full queue, and order of arrival whatever the places. */
	CHECK(add(5, 1, 3, 20, TRUE));
	CHECK(add(6, 2, 3, 0, FALSE));
	CHECK(add(5, 3, 2, 60, FALSE));
	CHECK(add(5, 4, 1, 100, TRUE));
	CHECK(!add(5, 9, 1, 100, TRUE));
	nwk_pendRouteFound(5);
	CHECK(saw(
		"send 0005 from 1001 h1 s1 r1 m2001 010203 send 0005 from 1003 h3 s3 r0 m2003 0304 "
		"send 0005 from 1004 h4 s4 r1 m2004 04 "));
	/* Queued again while sent: not taken a second time. */
	CHECK(add(5, 5, 2, 30, FALSE));
	requeue = 5;
	nwk_pendRouteFound(5);
	CHECK(saw("send 0005 from 1005 h5 s5 r0 m2005 0506 "));
	nwk_pendRouteFound(5);
	CHECK(saw("send 0005 from 1005 h5 s5 r0 m2005 0506 "));

	/* Failure: a relayed frame is reported to its source. */
	CHECK(add(5, 6, 1, 8, TRUE));
	CHECK(add(5, 7, 1, 8, FALSE));
	nwk_pendRouteFailed(5);
	CHECK(saw("status 1006 st0 0005 done 0005 h6 st208 own0 done 0005 h7 st208 own1 "));

	/* The place of h2, waiting since the start: it ages out. */
	for (i = 0; i < 59; i++) {
		nwk_pendSecondTick();
	}
	CHECK(saw(""));
	CHECK(add(8, 8, 1, 8, FALSE));
	nwk_pendSecondTick();
	CHECK(saw("done 0006 h2 st208 own1 "));
	nwk_pendClear();
	CHECK(saw("done 0008 h8 st25 own1 "));
	nwk_pendClear();
	CHECK(saw(""));
	CHECK(g_mPool.usedNum == 0);
	return t_failed != 0;
}
