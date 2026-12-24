/* SOURCES: src/common/zb_task_queue.c src/common/zb_buffer.c
 * ROLE: router */
/* The task queues and the packet buffers as seen from outside (common.md 3, 4). */
#include "zbi.h"
#include "drv_hw.h"
#include "ev.h"
#include "ev_buffer.h"
#include "test.h"

u8 ZB_BUF_POOL_SIZE = ZB_BUF_POOL_NUM;
u8 ZB_TASKQ_USERUSE_SIZE = 32;
u8 RX_ZBBUF_OFFSET;
zb_buf_pool_t g_mPool;
tl_zbtaskq_user_t taskQ_user;
zb_info_t g_zbInfo;
tl_zb_mac_ctx_t g_zbMacCtx;
sys_diagnostics_t g_sysDiags;

static int reports;

static void cb(void *p)
{
}

u8 sys_exceptionPost(u16 line, u8 evt)
{
	reports++;
	return 0;
}

static void buffers(void)
{
	zb_buf_t *a, *b;
	u8 *q;
	int i;

	tl_zbBufferInit();
	a = zb_buf_allocate();
	CHECK(a != NULL && a->hdr.used == 1 && a->next == NULL);
	memset(a->buf, 0x5a, ZB_BUF_SIZE);
	a->hdr.id = 7;
	CHECK(zb_buf_free(a) == BUFFER_SUCC && !a->hdr.used && a->hdr.handle == 0xff);
	b = zb_buf_allocate();
	CHECK(b == a && b->allocCnt == 2 && b->freeCnt == 1);
	for (q = b->buf, i = 0; i < ZB_BUF_SIZE; i++) {
		CHECK(q[i] == 0);
	}
	CHECK(b->hdr.id == 0 && b->hdr.handle == 0 && b->next == NULL);

	/* Wrong pointers are reported and ignored. */
	reports = 0;
	CHECK(zb_buf_free((zb_buf_t *)(b->buf + 1)) == BUFFER_SUCC && b->hdr.used);
	CHECK(zb_buf_free(NULL) == BUFFER_SUCC && reports == 2);
	zb_buf_free(b);
	zb_buf_free(b);
	CHECK(reports == 3);
}

static void queues(void)
{
	static u8 item[TL_ZBTASKQ_STACKUSE_SIZE + 1];
	tl_zb_task_t t, out;
	u8 idx;
	int i;

	zb_sched_init();
	CHECK(zb_isTaskDone());
	for (idx = TL_Q_MAC2NWK; idx < TL_Q_TYPE_MAX; idx++) {
		int k;

		/* Twice, so that the indices wrap. */
		for (k = 0; k < 20; k++) {
			for (i = 0; i < TL_ZBTASKQ_STACKUSE_SIZE; i++) {
				t.tlCb = NULL;
				t.data = item + i;
				CHECK(tl_zbTaskQPush(idx, &t) == ZB_RET_OK);
			}
			CHECK(tl_zbTaskQPush(idx, &t) == ZB_RET_OVERFLOW);
			CHECK(!zb_isTaskDone());
			for (i = 0; i < TL_ZBTASKQ_STACKUSE_SIZE; i++) {
				CHECK(tl_zbTaskQPop(idx, &out) != NULL && out.data == item + i);
			}
			CHECK(tl_zbTaskQPop(idx, &out) == NULL && out.data == NULL);
		}
		CHECK(zb_isTaskDone());
	}
	CHECK(tl_zbTaskQPush(TL_Q_TYPE_MAX, &t) == ZB_RET_OVERFLOW);
	CHECK(tl_zbTaskQPop(TL_Q_TYPE_MAX, &out) == NULL);

	/* The user queue keeps the function. */
	for (i = 0; i < ZB_TASKQ_USERUSE_SIZE; i++) {
		CHECK(tl_zbTaskPost(cb, item + (i & 7)) == ZB_RET_OK);
	}
	CHECK(tl_zbUserTaskQNum() == ZB_TASKQ_USERUSE_SIZE && !zb_isTaskDone());
	reports = 0;
	CHECK(tl_zbTaskPost(cb, NULL) == ZB_RET_OVERFLOW && reports == 1);
	CHECK(tl_zbTaskQPop(TL_Q_EV_TASK, &out) != NULL && out.tlCb == cb && out.data == item);
}

static void primitives(void)
{
	zb_buf_t *b[TL_ZBTASKQ_STACKUSE_SIZE + 3];
	tl_zb_task_t out;
	int i;

	zb_sched_init();
	tl_zbBufferInit();
	for (i = 0; i < TL_ZBTASKQ_STACKUSE_SIZE + 3; i++) {
		b[i] = zb_buf_allocate();
	}
	CHECK(tl_zbPrimitivePost(TL_Q_EV_TASK, 1, b[0]) == ZB_RET_OVERFLOW);
	CHECK(tl_zbPrimitivePost(TL_Q_TYPE_MAX, 1, b[0]) == ZB_RET_OVERFLOW);
	reports = 0;
	CHECK(tl_zbPrimitivePost(TL_Q_MAC2NWK, 1, NULL) == ZB_RET_OVERFLOW && reports == 1);
	for (i = 0; i < TL_ZBTASKQ_STACKUSE_SIZE; i++) {
		CHECK(tl_zbPrimitivePost(TL_Q_MAC2NWK, (u8)(i + 1), b[i]) == ZB_RET_OK);
	}
	/* A received frame is released on overflow, without a report. */
	reports = 0;
	CHECK(tl_zbPrimitivePost(TL_Q_MAC2NWK, MAC_MCPS_DATA_IND, b[i]) == ZB_RET_OVERFLOW);
	CHECK(reports == 0 && !b[i]->hdr.used);
	i++;
	CHECK(tl_zbPrimitivePost(TL_Q_MAC2NWK, 1, b[i]) == ZB_RET_OVERFLOW);
	CHECK(reports == 1 && b[i]->hdr.used);
	CHECK(tl_zbTaskQPop(TL_Q_MAC2NWK, &out) != NULL && out.data == b[0] && b[0]->hdr.id == 1);
	/* A released buffer in a queue is queued and reported. */
	zb_buf_free(b[i]);
	reports = 0;
	CHECK(tl_zbPrimitivePost(TL_Q_NWK2MAC, 1, b[i]) == ZB_RET_OK && reports == 1);
}

int main(void)
{
	buffers();
	queues();
	primitives();
	return t_failed != 0;
}
