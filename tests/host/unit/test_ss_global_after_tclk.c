/* SOURCES: src/ss/ss_frame.c src/ss/ss_ccm.c tests/host/aes128.c
 * ROLE: ed */
/* With a verified unique key for a device, a frame of its address under the
 * global key is refused (R22 4.4.1.2 step 3). */
#include "zbi.h"
#include "ss_int.h"
#include "test.h"

#define HDR 2

ss_info_base_t ss_ib;
tl_zb_neighbor_entry_t g_zb_neighborTbl;
aps_pib_attributes_t aps_ib;
zb_info_t g_zbInfo;
sys_diagnostics_t g_sysDiags;
const u8 tcLinkKeyCentralDefault[16];
const u8 linkKeyDistributedCertification[16];
const u8 linkKeyDistributedMaster[16];

static const u8 tcExt[8] = {1, 2, 3, 4, 5, 6, 7, 8};
static u8 pairAttr;
static bool havePair;
static u32 counter = 100;

bool ss_frameCounterTake(u32 *c)
{
	*c = counter++;
	return TRUE;
}

u8 ss_devKeyPairFind(addrExt_t ext, ss_dev_pair_set_t *pair)
{
	if (!havePair || memcmp(ext, tcExt, 8) != 0) {
		return NV_ITEM_NOT_FOUND;
	}
	memset(pair, 0, sizeof *pair);
	memcpy(pair->device_address, tcExt, 8);
	memset(pair->linkKey, 0x77, 16);
	pair->apsLinkKeyType = SS_UNIQUE_LINK_KEY;
	pair->keyAttr = pairAttr;
	return NV_SUCC;
}

bool ss_linkKeyFor(const u8 *dst, u8 *key, bool *unique)
{
	memset(key, 0x55, 16); /* the global key of the sender */
	*unique = FALSE;
	return TRUE;
}

/* A frame of the TC address under the global key. */
static bool globalAccepted(void)
{
	u8 frame[HDR + 64] = {0x21, 1};
	ss_apsSecInfo_t info;
	u8 len, auxLen;

	CHECK(ss_apsSecure(frame, HDR, 4, tcExt, SS_KEYID_DATA, TRUE));
	len = HDR + 13 + 4 + 4;
	return ss_apsUnsecure(frame, HDR, &len, 0x0000, &auxLen, &info);
}

int main(void)
{
	ss_ib.securityLevel = 5;
	ss_ib.tcLinkKeyType = SS_GLOBAL_LINK_KEY;
	memset(ss_ib.tcLinkKey = (u8[16]){0}, 0x55, 16);
	memcpy(g_zbNIB.ieeeAddr, tcExt, 8);
	aps_ib.aps_authenticated = 1;

	CHECK(globalAccepted()); /* no pair yet */
	havePair = TRUE;
	pairAttr = SS_UNVERIFIED_KEY; /* the key is not confirmed yet */
	CHECK(globalAccepted());
	pairAttr = SS_VERIFIED_KEY;
	CHECK(!globalAccepted());
	return t_failed != 0;
}
