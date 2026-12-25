/* SOURCES: src/ss/ss_frame.c src/ss/ss_ccm.c tests/host/aes128.c
 * ROLE: router */
/* A frame under the previous network key is accepted once: that key keeps its
 * own frame counter for every sender (R22 4.3.1.2). */
#include "zbi.h"
#include "ss_int.h"
#include "test.h"

#define HDR 8
#define LEN (HDR + 14 + 4 + 4)

ss_info_base_t ss_ib;
aps_pib_attributes_t aps_ib;
zb_info_t g_zbInfo;
sys_diagnostics_t g_sysDiags;
const u8 tcLinkKeyCentralDefault[16];
const u8 linkKeyDistributedCertification[16];
const u8 linkKeyDistributedMaster[16];

tl_zb_neighbor_entry_t g_zb_neighborTbl;
/* The entry of the sender, in the table as in the stack. */
#define sender g_zb_neighborTbl.neighborTbl[at]
static int at = 1;
static u32 counter = 100;

static bool noBuffers;

u8 *ev_buf_allocate(u16 size)
{
	static u8 pool[4][160];
	static u8 used;

	return !noBuffers && size <= sizeof pool[0] && used < 4 ? pool[used++] : NULL;
}

bool ss_frameCounterTake(u32 *c)
{
	*c = counter++;
	return TRUE;
}

tl_zb_normal_neighbor_entry_t *nwk_neTblGetByExtAddr(addrExt_t ext)
{
	(void)ext;
	return &sender;
}

static void use(u8 slot)
{
	ss_ib.activeSecureMaterialIndex = slot;
	ss_ib.activeKeySeqNum = ss_ib.nwkSecurMaterialSet[slot].keySeqNum;
}

/* A frame secured by the sender under the key of a slot. */
static void make(u8 *frame, u8 slot)
{
	u8 active = ss_ib.activeSecureMaterialIndex;

	memset(frame, 0, HDR + 64);
	use(slot);
	CHECK(ss_nwkSecure(frame, HDR, 4));
	use(active);
}

static bool receive(const u8 *frame)
{
	static zb_buf_t buf;
	u8 len = LEN;

	memcpy(buf.buf, frame, LEN);
	return ss_nwkUnsecure(&buf, buf.buf, HDR, &len, 0x1111);
}

int main(void)
{
	u8 first[HDR + 64], second[HDR + 64], newer[HDR + 64], late[HDR + 64];

	memset(ss_ib.nwkSecurMaterialSet[0].key, 0x42, 16);
	memset(ss_ib.nwkSecurMaterialSet[1].key, 0x43, 16);
	ss_ib.nwkSecurMaterialSet[1].keySeqNum = 1;

	make(first, 0);
	CHECK(receive(first));
	make(second, 0);
	CHECK(receive(second));

	/* This device switches; the sender has not yet. */
	use(1);
	CHECK(!receive(second));
	make(late, 0);
	CHECK(receive(late));
	CHECK(!receive(late));

	/* The sender switches: the old counter is not lost. With no buffer to
	 * keep it the frame is dropped and the entry stays. */
	make(newer, 1);
	noBuffers = true;
	CHECK(!receive(newer));
	CHECK(sender.keySeqNum == 0);
	noBuffers = false;
	CHECK(receive(newer));
	CHECK(!receive(first));
	CHECK(!receive(late));
	make(late, 0);
	CHECK(receive(late));
	CHECK(!receive(late));
	CHECK(!receive(newer));

	/* Another device in the same entry does not inherit what was kept for
	 * this one: its lower counter is taken. */
	{
		u8 other[HDR + 64];
		u32 kept = counter;

		memset(g_zbNIB.ieeeAddr, 0x77, 8);
		counter = 5;
		make(other, 0);
		sender.keySeqNum = 1;
		sender.incomingFrameCnt = 0;
		CHECK(receive(other));
		CHECK(!receive(other));
		counter = kept;
	}

	/* An entry that counts for the active key only, its place not taken
	 * yet: a previous-key frame is dropped while its counter cannot be
	 * kept. */
	at = 14;
	sender.keySeqNum = 1;
	make(late, 0);
	noBuffers = true;
	CHECK(!receive(late));
	noBuffers = false;
	CHECK(receive(late));
	CHECK(!receive(late));
	return t_failed != 0;
}
