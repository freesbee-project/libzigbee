/* SOURCES: src/nwk/nwk_cmd.c
 * ROLE: router */
#include "zbi.h"
#include "nwk_int.h"
#include "test.h"

zb_info_t g_zbInfo;
ss_info_base_t ss_ib;

/* Every command that is too short for what it says it holds is refused, the
 * ones the role does not process too: they count as malformed (nwk-frames.md
 * 2). */
static void lengths(void)
{
	static const struct {
		u8 len; /* shortest valid length */
		u8 p[4];
	} c[] = {
		{6, {NWK_CMD_ROUTE_REQUEST, 0x00}},    {14, {NWK_CMD_ROUTE_REQUEST, 0x20}},
		{8, {NWK_CMD_ROUTE_REPLY, 0x00}},      {16, {NWK_CMD_ROUTE_REPLY, 0x10}},
		{16, {NWK_CMD_ROUTE_REPLY, 0x20}},     {24, {NWK_CMD_ROUTE_REPLY, 0x30}},
		{4, {NWK_CMD_NETWORK_STATUS}},         {2, {NWK_CMD_LEAVE}},
		{2, {NWK_CMD_ROUTE_RECORD, 0}},        {8, {NWK_CMD_ROUTE_RECORD, 3}},
		{2, {NWK_CMD_REJOIN_REQUEST}},         {4, {NWK_CMD_REJOIN_RESPONSE}},
		{2, {NWK_CMD_LINK_STATUS, 0x60}},      {11, {NWK_CMD_LINK_STATUS, 0x03}},
		{10, {NWK_CMD_NETWORK_REPORT, 0}},     {14, {NWK_CMD_NETWORK_REPORT, 2}},
		{13, {NWK_CMD_NETWORK_UPDATE}},        {3, {NWK_CMD_ENDDEVTIMEOUT_REQUEST}},
		{3, {NWK_CMD_ENDDEVTIMEOUT_RESPONSE}},
	};
	u8 p[32];
	nwkCmd_t cmd;
	u8 i;

	for (i = 0; i < sizeof c / sizeof c[0]; i++) {
		memset(p, 0, sizeof p);
		memcpy(p, c[i].p, sizeof c[i].p);
		CHECK(nwk_cmdParse(p, c[i].len, &cmd));
		CHECK(!nwk_cmdParse(p, (u8)(c[i].len - 1), &cmd));
	}
	p[0] = 0x0d;
	CHECK(!nwk_cmdParse(p, sizeof p, &cmd));
	p[0] = 0;
	CHECK(!nwk_cmdParse(p, sizeof p, &cmd));
}

/* Fields of the commands only a router takes. */
static void own(void)
{
	static const u8 rrep[] = {
		NWK_CMD_ROUTE_REPLY, 0x20, 7, 1, 0, 2, 0, 9, 1, 2, 3, 4, 5, 6, 7, 8};
	u8 p[32];
	nwkCmd_t cmd;

	CHECK(nwk_cmdParse(rrep, sizeof rrep, &cmd));
	CHECK(cmd.rrep.routeReqId == 7 && cmd.rrep.originatorAddr == 1);
	CHECK(cmd.rrep.responderAddr == 2 && cmd.rrep.pathCost == 9);
	CHECK(memcmp(cmd.rrep.responderIeeeAddr, rrep + 8, 8) == 0);
	CHECK(nwk_cmdBuild(p, &cmd) == sizeof rrep && memcmp(p, rrep, sizeof rrep) == 0);
}

int main(void)
{
	lengths();
	own();
	return t_failed != 0;
}
