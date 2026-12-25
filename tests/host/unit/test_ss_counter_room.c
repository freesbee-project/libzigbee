/* SOURCES: src/ss/ss_ib.c src/ss/ss_frame.c src/ss/ss_ccm.c tests/host/aes128.c
 *   src/nwk/nwk_addr_map.c
 * ROLE: coordinator */
/* With no room left for an incoming counter, a unique pair is not stored and a
 * frame of a device whose counter cannot be remembered is not accepted
 * (ss.md 4.2, R22 4.4.1.2). */
#include "zbi.h"
#include "ss_int.h"
#include "drv_nv.h"
#include "test.h"

#define HDR 2

u16 TL_ZB_NWK_ADDR_MAP_SIZE = 2;
aps_pib_attributes_t aps_ib;
nwk_ctx_t g_zbNwkCtx;
zb_info_t g_zbInfo;
sys_diagnostics_t g_sysDiags;
tl_zb_addr_map_t g_nwkAddrMap;
tl_zb_neighbor_entry_t g_zb_neighborTbl;
const u8 tcLinkKeyCentralDefault[16];
const addrExt_t g_zero_addr;
zdo_appIndCb_t *zdoAppIndCbLst;

static ss_dev_pair_set_t recs[4];
static u8 valid[4];

nv_sts_t nv_flashReadByIndex(u8 id, u8 itemId, u8 opSect, u16 opIdx, u16 len, u8 *buf)
{
	if (opSect != 0 || opIdx >= 4 || !valid[opIdx]) {
		return NV_ITEM_NOT_FOUND;
	}
	memcpy(buf, &recs[opIdx], sizeof recs[0]);
	return NV_SUCC;
}

nv_sts_t nv_flashReadNew(u8 single, u8 id, u8 itemId, u16 len, u8 *buf)
{
	itemIfno_t *info = (itemIfno_t *)buf;

	if (single) {
		return NV_ITEM_NOT_FOUND;
	}
	info->opSect = 0;
	info->opIndex = 0;
	return NV_SUCC;
}

nv_sts_t nv_flashWriteNew(u8 single, u16 id, u8 itemId, u16 len, u8 *buf)
{
	int i;

	for (i = 0; i < 4; i++) {
		if (!valid[i]) {
			memcpy(&recs[i], buf, sizeof recs[0]);
			valid[i] = 1;
			return NV_SUCC;
		}
	}
	return NV_NOT_ENOUGH_SAPCE;
}

static addrExt_t devA = {1}, devB = {2}, devC = {3};

static void pairOf(ss_dev_pair_set_t *p, const u8 *ext)
{
	memset(p, 0, sizeof *p);
	memcpy(p->device_address, ext, 8);
	memset(p->linkKey, ext[0], 16);
	p->apsLinkKeyType = SS_UNIQUE_LINK_KEY;
	p->keyAttr = SS_VERIFIED_KEY;
}

/* A frame from dev under the key of its pair. */
static bool accepted(const u8 *dev)
{
	u8 frame[HDR + 64] = {0x21, 1};
	ss_apsSecInfo_t info;
	u8 len, auxLen;

	memcpy(g_zbNIB.ieeeAddr, dev, 8);
	if (!ss_apsSecure(frame, HDR, 4, dev, SS_KEYID_DATA, TRUE)) {
		return FALSE;
	}
	len = HDR + SS_APS_AUX_LEN(SS_KEYID_DATA, TRUE) + 4 + 4;
	return ss_apsUnsecure(frame, HDR, &len, 0x1234, &auxLen, &info);
}

int main(void)
{
	ss_dev_pair_set_t p, got;

	ss_ib.securityLevel = 5;
	ss_ib.tcLinkKeyType = SS_GLOBAL_LINK_KEY;
	ss_ib.tcLinkKey = (u8[16]){0};
	ss_ib.outgoingFrameCounter = 100;
	ss_ib.prevOutgoingFrameCounter = 100;

	/* A pair stored while there was room: its frames are accepted. */
	pairOf(&p, devA);
	ss_devKeyPairSave(&p);
	CHECK(ss_devKeyPairFind(devA, &got) == NV_SUCC);
	CHECK(accepted(devA));

	/* A second pair takes the last record of the map. */
	pairOf(&p, devB);
	ss_devKeyPairSave(&p);
	CHECK(accepted(devB));

	/* The map is full of counters: a third pair is not stored, whatever the
	 * count of pairs says. */
	ss_ib.devKeyPairNum = 0;
	pairOf(&p, devC);
	ss_devKeyPairSave(&p);
	CHECK(!valid[2]);
	CHECK(ss_devKeyPairFind(devC, &got) != NV_SUCC);

	/* A pair that is in NV and has no place for its counter, as after a
	 * restart with the map taken by others. */
	valid[2] = 1;
	pairOf(&recs[2], devC);
	CHECK(!accepted(devC));
	CHECK(accepted(devA));

	/* Room again: tracked, and its replay is refused. */
	CHECK(ss_devKeyPairDelete(devB) == NV_SUCC);
	CHECK(accepted(devC));
	CHECK(ss_pairCounterGet(devC) != 0);
	return t_failed != 0;
}
