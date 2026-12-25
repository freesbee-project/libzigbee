/* SOURCES: src/ss/ss_cmd.c
 * ROLE: ed */
/* A network key used before may come back under a new sequence number
 * (A, B, A): it is stored again. */
#include "zbi.h"
#include "ss_int.h"
#include "test.h"

ss_info_base_t ss_ib;
ev_timer_event_t *ss_devKeyTimer;
aps_pib_attributes_t aps_ib;
zb_info_t g_zbInfo;
tl_zb_addr_map_t g_nwkAddrMap;
const addrExt_t g_zero_addr;
ss_dev_keyPair_t g_ssDevKeyPair;

static void transportKey(u8 key, u8 seq)
{
	static zb_buf_t buf;
	u8 cmd[35] = {0x05, 0x01};
	ss_apsCmdInd_t ind;

	memset(cmd + 2, key, 16);
	cmd[18] = seq;
	memset(cmd + 19, 0x11, 8); /* destination */
	memset(cmd + 27, 0x22, 8); /* source: the TC */
	memset(&ind, 0, sizeof ind);
	ind.cmd = cmd;
	ind.len = sizeof cmd;
	ind.srcAddr = 0x0000;
	ind.dstAddr = 0xfffd;
	ind.nwkSecured = TRUE;
	ss_apsCmdHandle(&buf, &ind);
}

int main(void)
{
	memset(NIB_IEEE_ADDRESS(), 0x11, 8);
	memset(ss_ib.trust_center_address, 0x22, 8);
	memset(ss_ib.nwkSecurMaterialSet[0].key, 0xB, 16); /* B in use */
	ss_ib.nwkSecurMaterialSet[0].keySeqNum = 6;
	ss_ib.activeKeySeqNum = 6;
	memset(ss_ib.nwkSecurMaterialSet[1].key, 0xA, 16); /* A was before */
	ss_ib.nwkSecurMaterialSet[1].keySeqNum = 5;
	aps_ib.aps_authenticated = 1;

	transportKey(0xA, 5); /* a repeat of the old one */
	CHECK(ss_ib.nwkSecurMaterialSet[1].keySeqNum == 5);
	transportKey(0xA, 7);
	CHECK(ss_ib.nwkSecurMaterialSet[1].keySeqNum == 7);
	CHECK(ss_ib.nwkSecurMaterialSet[0].keySeqNum == 6);
	return t_failed != 0;
}
