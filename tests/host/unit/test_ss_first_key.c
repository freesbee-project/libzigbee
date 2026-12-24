/* SOURCES: src/ss/ss_frame.c src/ss/ss_ccm.c tests/host/aes128.c
 * ROLE: ed */
/* A factory-new device joining through a router does not know yet whether the
 * network is distributed: the distributed keys are tried too (ss.md 3.3, 6.4),
 * each only when ss_pubLinkKeySelect permits it. */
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
const u8 linkKeyDistributedMaster[16] = {0x44};
const u8 linkKeyDistributedCertification[16] = {0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0x33,
						0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0x33};

static const u8 parentExt[8] = {1, 2, 3, 4, 5, 6, 7, 8};
static u8 mask;
static u32 counter = 100;

u8 ss_pubLinkKeyMask(void)
{
	return mask;
}

bool is_device_factory_new(void)
{
	return TRUE;
}

bool ss_frameCounterTake(u32 *c)
{
	*c = counter++;
	return TRUE;
}

u8 ss_devKeyPairFind(addrExt_t ext, ss_dev_pair_set_t *pair)
{
	return NV_ITEM_NOT_FOUND;
}

bool ss_linkKeyFor(const u8 *dst, u8 *key, bool *unique)
{
	memset(key, 0x33, 16); /* the certification key of the sender */
	*unique = FALSE;
	return TRUE;
}

/* A Transport-Key under the distributed certification key. */
static bool accepted(u16 src)
{
	u8 frame[HDR + 64] = {0x21, 1};
	ss_apsSecInfo_t info;
	u8 len, auxLen;

	CHECK(ss_apsSecure(frame, HDR, 4, parentExt, SS_KEYID_KEY_TRANSPORT, TRUE));
	len = HDR + 13 + 4 + 4;
	return ss_apsUnsecure(frame, HDR, &len, src, &auxLen, &info);
}

int main(void)
{
	ss_ib.securityLevel = 5;
	ss_ib.tcLinkKey = (u8[16]){0};
	ss_ib.distributeLinkKey = (u8[16]){0};
	memcpy(g_zbNIB.ieeeAddr, parentExt, 8);

	mask = LINKKEY_MASTER_KEY_EN;
	CHECK(!accepted(0x1234));
	mask = LINKKEY_MASTER_KEY_EN | LINKKEY_CERTIFICATION_KEY_EN;
	CHECK(!accepted(0x0000)); /* the coordinator: a Trust Center */
	CHECK(accepted(0x1234));
	CHECK(ss_ib.distributeLinkKey == (u8 *)linkKeyDistributedCertification);
	return t_failed != 0;
}
