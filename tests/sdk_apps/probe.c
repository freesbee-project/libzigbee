/* SPDX-License-Identifier: Apache-2.0 */
/* Linked into a sample application (PROBE=1). Once the device is joined it
 *   1. sends itself a Simple_Desc_req; when the answer says success, it sends
 *      a frame on cluster 0xFC01 to the coordinator;
 *   2. rejoins on its channel and, once back, sends a frame on cluster
 *      0xFC02;
 *   3. leaves with the rejoin flag and, once back, sends a frame on cluster
 *      0xFC03;
 *   4. leaves the network and, once out, steers to join again.
 * When a stack saves its security state after the leave with the old network
 * key or a stale number of key pairs, the probe stops the device, so that it
 * never joins again. tests/emulator/run.py watches the air. */
#include "tl_common.h"
#include "zb_api.h"
#include "bdb.h"

#define PROBE_CLUSTER  0xFC01
#define REJOIN_CLUSTER 0xFC02
#define BACK_CLUSTER   0xFC03

extern void __real_zdo_init(void);
extern void __real_zdo_ssInfoSaveToFlash(void);

static u8 oldKey[CCM_KEY_SIZE];
static u8 leaving;
static u8 rejoining;

static void report(u16 cluster)
{
	epInfo_t dst;
	u8 data = 0;
	u8 cnt;

	TL_SETSTRUCTCONTENT(dst, 0);
	dst.dstAddrMode = APS_SHORT_DSTADDR_WITHEP;
	dst.dstAddr.shortAddr = 0x0000;
	dst.dstEp = 1;
	dst.profileId = 0x0104;
	af_dataSend(1, &dst, cluster, 1, &data, &cnt);
}

static void answer(void *arg)
{
	if (((zdo_zdpDataInd_t *)arg)->status == ZDO_SUCCESS) {
		report(PROBE_CLUSTER);
	}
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
	if (rejoining == 1 && n == 3) {
		report(REJOIN_CLUSTER);
		rejoining = 2;
	} else if (rejoining == 0 && n == 6) {
		rejoining = 1;
		n = 0;
		zb_rejoinReq(1ul << g_zbMacPib.phyChannelCur, 3);
	} else if (rejoining == 2 && n == 6) {
		nlme_leave_req_t req;

		rejoining = 3;
		n = 0;
		TL_SETSTRUCTCONTENT(req, 0);
		req.rejoin = TRUE;
		zb_nlmeLeaveReq(&req);
	} else if (rejoining == 3 && n == 6) {
		/* Late enough for a router to have finished its leave. */
		report(BACK_CLUSTER);
		rejoining = 4;
	} else if (n == 4 && rejoining == 0) {
		zdo_simple_descriptor_req_t req;
		u8 seq;

		req.nwk_addr_interest = zb_getLocalShortAddr();
		req.endpoint = 1;
		zb_zdoSimpleDescReq(zb_getLocalShortAddr(), &req, &seq, answer);
	} else if (rejoining == 4 && n == 9) {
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
