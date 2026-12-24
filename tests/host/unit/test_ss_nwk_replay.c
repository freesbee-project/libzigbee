/* SOURCES: src/ss/ss_frame.c src/ss/ss_ccm.c tests/host/aes128.c
 * ROLE: router */
/* The frame counter is kept for the sender named in the auxiliary header, not
 * for the MAC source, which the NWK MIC does not cover (R22 4.3.1.2). */
#include "zbi.h"
#include "ss_int.h"
#include "test.h"

#define HDR 8

ss_info_base_t ss_ib;
aps_pib_attributes_t aps_ib;
zb_info_t g_zbInfo;
sys_diagnostics_t g_sysDiags;
const u8 tcLinkKeyCentralDefault[16];
const u8 linkKeyDistributedCertification[16];
const u8 linkKeyDistributedMaster[16];

tl_zb_neighbor_entry_t g_zb_neighborTbl;
/* The entry of the sender, in the table as in the stack. */
#define sender g_zb_neighborTbl.neighborTbl[1]
static const u8 senderExt[8] = {1, 2, 3, 4, 5, 6, 7, 8};
static u32 counter = 100;

bool ss_frameCounterTake(u32 *c)
{
	*c = counter++;
	return TRUE;
}

tl_zb_normal_neighbor_entry_t *nwk_neTblGetByShortAddr(u16 shortAddr)
{
	return shortAddr == 0x1111 ? &sender : NULL;
}

tl_zb_normal_neighbor_entry_t *nwk_neTblGetByExtAddr(addrExt_t ext)
{
	return memcmp(ext, senderExt, 8) == 0 ? &sender : NULL;
}

/* Secures a frame as the sender does; returns its length. */
static u8 make(u8 *frame)
{
	memset(frame, 0, HDR + 64);
	CHECK(ss_nwkSecure(frame, HDR, 4));
	return HDR + 14 + 4 + 4;
}

static bool receive(const u8 *frame, u8 len, u16 macSrc)
{
	static zb_buf_t buf;

	memcpy(buf.buf, frame, len);
	return ss_nwkUnsecure(&buf, buf.buf, HDR, &len, macSrc);
}

int main(void)
{
	u8 first[HDR + 64], second[HDR + 64];
	u8 len;

	memset(ss_ib.nwkSecurMaterialSet[0].key, 0x42, 16);
	memcpy(g_zbNIB.ieeeAddr, senderExt, 8);

	len = make(first);
	CHECK(receive(first, len, 0x1111));
	len = make(second);
	/* The MAC source of an unknown device does not hide the sender. */
	CHECK(receive(second, len, 0x2222));
	CHECK(!receive(first, len, 0x2222));
	CHECK(!receive(second, len, 0x2222));
	CHECK(!receive(second, len, 0x1111));
	return t_failed != 0;
}
