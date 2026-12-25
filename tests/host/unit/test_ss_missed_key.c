/* SOURCES: src/ss/ss_cmd.c
 * ROLE: ed */
/* A Switch-Key for a key the device never got: only a Trust Center rejoin
 * brings it back (R22 4.7.3.10.2). */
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

static int rejoins, switches;

void zdo_ssRejoinNeeded(void)
{
	rejoins++;
}

void ss_nwkKeySwitch(void)
{
	switches++;
}

static void switchKey(u8 seq)
{
	static zb_buf_t buf;
	u8 cmd[2] = {0x09, seq};
	ss_apsCmdInd_t ind;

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
	memset(ss_ib.trust_center_address, 0x22, 8);
	memset(ss_ib.nwkSecurMaterialSet[0].key, 1, 16);
	memset(ss_ib.nwkSecurMaterialSet[1].key, 2, 16);
	ss_ib.nwkSecurMaterialSet[0].keySeqNum = 5;
	ss_ib.nwkSecurMaterialSet[1].keySeqNum = 6;
	ss_ib.activeKeySeqNum = 5;

	switchKey(6);
	CHECK(switches == 1 && rejoins == 0);
	switchKey(5); /* the key in use */
	switchKey(4); /* an older one */
	CHECK(rejoins == 0);
	switchKey(7);
	CHECK(rejoins == 1);
	return t_failed != 0;
}
