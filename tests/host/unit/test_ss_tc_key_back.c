/* SOURCES: src/ss/ss_tc.c
 * ROLE: coordinator */
/* Going back to an earlier network key gives it a new sequence number, or the
 * devices would refuse the Switch-Key. */
#include "zbi.h"
#include "ss_int.h"
#include "test.h"

ss_info_base_t ss_ib;
aps_pib_attributes_t aps_ib;
u16 TL_ZB_NWK_ADDR_MAP_SIZE;
tl_zb_addr_map_t g_nwkAddrMap;
ss_tc_keyPair_t g_ssTcKeyPair[SS_TC_KEY_PAIR_CACHE_NUM];
const u8 tcLinkKeyCentralDefault[16];
zdo_appIndCb_t *zdoAppIndCbLst;
zb_info_t g_zbInfo;

int main(void)
{
	ss_tcUpdateNwkKey_t req;

	memset(ss_ib.trust_center_address, 0x22, 8);
	memset(ss_ib.nwkSecurMaterialSet[0].key, 0xB, 16);
	ss_ib.nwkSecurMaterialSet[0].keySeqNum = 6;
	ss_ib.activeKeySeqNum = 6;
	memset(ss_ib.nwkSecurMaterialSet[1].key, 0xA, 16);
	ss_ib.nwkSecurMaterialSet[1].keySeqNum = 5;

	memset(&req, 0, sizeof req);
	memset(req.key, 0xA, 16);
	CHECK(zb_tcUpdateNwkKey(&req) == ZDO_SUCCESS);
	CHECK(ss_ib.nwkSecurMaterialSet[1].keySeqNum == 7);
	return t_failed != 0;
}
