/* SPDX-License-Identifier: Apache-2.0 */
/* Linked into a sample application (PROBE=1). Once the device is joined it
 *   1. sends itself a Simple_Desc_req; when the answer says success, it sends
 *      a frame on cluster 0xFC01 to the coordinator;
 *   2. leaves the network and, once out, steers to join again.
 * When a stack saves its security state after the leave with the old network
 * key or a stale number of key pairs, the probe stops the device, so that it
 * never joins again. tests/emulator/run.py watches the air. */
#include "tl_common.h"
#include "zb_api.h"
#include "bdb.h"

#define PROBE_CLUSTER 0xFC01

extern void __real_zdo_init(void);
extern void __real_zdo_ssInfoSaveToFlash(void);

static u8 oldKey[CCM_KEY_SIZE];
static u8 leaving;

static void answer(void *arg)
{
	zdo_zdpDataInd_t *p = (zdo_zdpDataInd_t *)arg;
	epInfo_t dst;
	u8 status = p->status;
	u8 cnt;

	if (status != ZDO_SUCCESS) {
		return;
	}
	TL_SETSTRUCTCONTENT(dst, 0);
	dst.dstAddrMode = APS_SHORT_DSTADDR_WITHEP;
	dst.dstAddr.shortAddr = 0x0000;
	dst.dstEp = 1;
	dst.profileId = 0x0104;
	af_dataSend(1, &dst, PROBE_CLUSTER, 1, &status, &cnt);
}

static s32 step(void *arg)
{
	static u8 n;

	if (leaving) {
		if (!zb_isDeviceJoinedNwk() && ++n == 10) {
			leaving = 0;
			bdb_networkSteerStart();
			return -1;
		}
		return 0;
	}
	if (!zb_isDeviceJoinedNwk() || !aps_ib.aps_authenticated) {
		n = 0;
		return 0;
	}
	n++;
	if (n == 4) {
		zdo_simple_descriptor_req_t req;
		u8 seq;

		req.nwk_addr_interest = zb_getLocalShortAddr();
		req.endpoint = 1;
		zb_zdoSimpleDescReq(zb_getLocalShortAddr(), &req, &seq, answer);
	} else if (n == 7) {
		memcpy(oldKey, ss_ib.nwkSecurMaterialSet[ss_ib.activeSecureMaterialIndex].key,
		       CCM_KEY_SIZE);
		leaving = 1;
		zb_factoryReset();
		n = 0;
	}
	return 0;
}

void __wrap_zdo_init(void)
{
	__real_zdo_init();
	TL_ZB_TIMER_SCHEDULE(step, NULL, 1000);
}

void __wrap_zdo_ssInfoSaveToFlash(void)
{
	if (leaving && !zb_isDeviceJoinedNwk() &&
	    (!memcmp(oldKey, ss_ib.nwkSecurMaterialSet[0].key, CCM_KEY_SIZE) ||
	     !memcmp(oldKey, ss_ib.nwkSecurMaterialSet[1].key, CCM_KEY_SIZE) ||
	     ss_ib.devKeyPairNum != 0)) {
		while (1) {
		}
	}
	__real_zdo_ssInfoSaveToFlash();
}
