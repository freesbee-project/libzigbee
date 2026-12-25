/* SOURCES: src/zdo/zdo_mgr.c
 * ROLE: ed */
/* The rejoin with back off goes on from its own timer callbacks: a timer that
 * is started again there must not be removed by the callback's return. During
 * a backoff wait the manager takes other requests, an accepted join ends the
 * procedure, and only success is reported (zdo.md 4.6, zbapi.md). */
#include "zbi.h"
#include "zdo_int.h"
#include "zdo_if.h"
#include "zbi_tick.h"
#include "test.h"
#include "fake_timer.h"

u32 TRANSPORT_NETWORK_KEY_WAIT_TIME = 3000;
aps_pib_attributes_t aps_ib;
zb_info_t g_zbInfo;
nwk_ctx_t g_zbNwkCtx;
ss_info_base_t ss_ib;
zdo_appIndCb_t *zdoAppIndCbLst;
zdo_attrCfg_t zdo_cfg_attributes;

static int posted;
static int reports;
static u16 backoffTime = 30;
static nlme_join_cnf_t joinCnf;

static void startCnf(zdo_start_device_confirm_t *c)
{
	reports++;
}

static int discovered;

static void discDone(void)
{
	discovered++;
}

/* The confirm of the join in flight, a failure. */
static void joinFails(void)
{
	static zb_buf_t b;

	memset(&joinCnf, 0, sizeof joinCnf);
	joinCnf.status = 0xea;
	memcpy(b.buf, &joinCnf, sizeof joinCnf);
	zdo_nlmeJoinCnf(&b);
}

/* Runs the procedure up to its first backoff wait. */
static void toWait(void)
{
	int i;

	CHECK(zdo_nwkRejoinWithBackOff(1ul << 11, 3) == ZDO_SUCCESS);
	for (i = 0; i < 6 && !(t_running() != NULL && t_running()->period == 30000); i++) {
		t_expire(t_running());
		if (i > 0) {
			joinFails();
		}
	}
	CHECK(t_running() != NULL && t_running()->period == 30000);
}

zb_buf_t *zb_buf_allocate(void)
{
	static zb_buf_t buf;

	return &buf;
}

u8 tl_zbPrimitivePost(u8 layerQ, u8 primitive, void *arg)
{
	posted++;
	return ZB_RET_OK;
}

u8 zdo_af_get_rejoin_times(void)
{
	return 2;
}

u16 zdo_af_get_rejoin_duration(void)
{
	return 6;
}

u16 zdo_af_get_rejoin_backoff_time(void)
{
	return backoffTime;
}

u16 zdo_af_get_max_rejoin_backoff_time(void)
{
	return 90;
}

int main(void)
{
	static zdo_appIndCb_t cbs;
	nlme_nwkDisc_req_t disc;
	int i;

	cbs.zdpStartDevCnfCb = startCnf;
	zdoAppIndCbLst = &cbs;
	memset(aps_ib.aps_use_ext_panid, 0x11, sizeof aps_ib.aps_use_ext_panid);
	CHECK(zdo_nwkRejoinWithBackOff(1ul << 11, 3) == ZDO_SUCCESS);
	/* Attempt, attempt, end of the phase, backoff, attempt ... */
	for (i = 0; i < 6; i++) {
		CHECK(t_running() != NULL);
		if (t_running() == NULL) {
			break;
		}
		t_expire(t_running());
		/* Attempts are "rejoin duration" apart, whatever the scan
		 * duration (zdo_api.h). */
		if (i == 0) {
			CHECK(t_running() != NULL && t_running()->period == 6000);
		}
	}
	zdo_nwkRejoinWithBackOffStop();
	joinFails();

	/* A discovery during the wait: accepted, and the wait goes on. */
	toWait();
	CHECK(zdo_ifZdoNwkManagerIdle());
	CHECK(zdo_nwkRejoinWithBackOff(1ul << 11, 3) == ZDO_INVALID_REQUEST);
	zdo_cfg_attributes.config_nwk_scan_attempts = 2;
	zdo_cfg_attributes.config_nwk_time_btwn_scans = 100;
	memset(&disc, 0, sizeof disc);
	disc.scanChannels = 1ul << 11;
	disc.scanDuration = 3;
	CHECK(zdo_nwkDiscoveryStart(&disc, discDone) == ZDO_SUCCESS);
	zdo_nwkDiscoveryStop();
	{
		static zb_buf_t b;

		zdo_nlmeDiscoveryCnf(&b);
	}
	CHECK(t_running() != NULL && t_running()->period == 30000);

	/* A single rejoin during the wait ends the procedure: its failure is
	 * reported, and no timer of the procedure is left. */
	reports = 0;
	CHECK(zdo_nwkRejoinStart(1ul << 11, 3) == ZDO_SUCCESS);
	CHECK(t_running() == NULL);
	joinFails();
	CHECK(reports == 1);

	/* The end of the procedure without success is not reported. */
	reports = 0;
	backoffTime = 0;
	CHECK(zdo_nwkRejoinWithBackOff(1ul << 11, 3) == ZDO_SUCCESS);
	for (i = 0; i < 6 && t_running() != NULL; i++) {
		t_expire(t_running());
		joinFails();
	}
	CHECK(t_running() == NULL);
	CHECK(zdo_ifZdoNwkManagerIdle());
	CHECK(reports == 0 && !g_zbNwkCtx.joined);

	/* No timer in the pool. The back off: the tick starts what was owed. */
	backoffTime = 30;
	t_poolFull = 1;
	CHECK(zdo_nwkRejoinWithBackOff(1ul << 11, 3) == ZDO_SUCCESS);
	CHECK(t_running() == NULL);
	t_poolFull = 0;
	zdo_secondTick();
	CHECK(t_running() != NULL);
	zdo_nwkRejoinWithBackOffStop();
	joinFails();
	zdo_secondTick();
	CHECK(t_running() == NULL);

	/* The discovery: the next scan is made on the tick, and it ends. */
	CHECK(zdo_nwkDiscoveryStart(&disc, discDone) == ZDO_SUCCESS);
	t_poolFull = 1;
	{
		static zb_buf_t b;

		zdo_nlmeDiscoveryCnf(&b);
		CHECK(t_running() == NULL);
		t_poolFull = 0;
		discovered = 0;
		zdo_secondTick();
		zdo_nlmeDiscoveryCnf(&b);
		CHECK(discovered == 1);
	}
	CHECK(zdo_ifZdoNwkManagerIdle());
	return t_failed != 0;
}
