/* SOURCES: src/common/zb_timer.c
 * ROLE: router */
/* A pool timer is held only while it runs, and a callback that stops or
 * restarts its own timer never ends another one (common.md 5). */
#include "zbi.h"
#include "ev_timer.h"
#include "test.h"
#include "fake_timer.h"

static ev_timer_event_t *a, *b;
static int mode;

static int cb(void *arg)
{
	(void)arg;
	if (mode == 1) {
		zbi_timerStop(&a);
		zbi_timerStart(&b, cb, 5); /* takes a free slot, not this one */
		mode = 0;
		return zbi_timerNext(&a, 100);
	}
	if (mode == 2) {
		mode = 0;
		zbi_timerStart(&a, cb, 7);
	}
	return zbi_timerNext(&a, -1);
}

int main(void)
{
	ev_timer_event_t *e;

	zbi_timerStart(&a, cb, 10);
	CHECK(a != NULL && a->period == 10);
	t_expire(a);
	CHECK(a == NULL && t_running() == NULL);

	/* Stopped by its own callback, which then asks to run again. */
	mode = 1;
	zbi_timerStart(&a, cb, 10);
	e = a;
	t_expire(e);
	CHECK(a == NULL && b != NULL && b != e);
	CHECK(ev_timer_exist(e));
	t_expire(e);
	CHECK(!ev_timer_exist(e) && ev_timer_exist(b));
	zbi_timerStop(&b);
	CHECK(t_running() == NULL);

	/* Restarted by its own callback, which returns an end. */
	mode = 2;
	zbi_timerStart(&a, cb, 10);
	e = a;
	t_expire(e);
	CHECK(a != NULL && a != e && a->period == 7);
	CHECK(!ev_timer_exist(e) && ev_timer_exist(a));
	return t_failed != 0;
}
