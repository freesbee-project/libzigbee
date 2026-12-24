/* SOURCES: src/nwk/nwk_cmd.c
 * ROLE: ed */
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

/* What an end device sends and processes. */
static void own(void)
{
	static const u8 rsp[] = {NWK_CMD_REJOIN_RESPONSE, 0x34, 0x12, 0x00};
	static const u8 leave[] = {NWK_CMD_LEAVE, 0x60};
	u8 p[32];
	nwkCmd_t cmd;

	CHECK(nwk_cmdParse(rsp, sizeof rsp, &cmd));
	CHECK(cmd.rejoinRsp.nwkAddr == 0x1234 && cmd.rejoinRsp.rejoinStatus == 0);
	CHECK(nwk_cmdParse(leave, sizeof leave, &cmd));
	CHECK(cmd.leave.options.rejoin && cmd.leave.options.request &&
	      !cmd.leave.options.removeChildren);
	CHECK(nwk_cmdBuild(p, &cmd) == sizeof leave && memcmp(p, leave, sizeof leave) == 0);
	memset(&cmd, 0, sizeof cmd);
	cmd.cmdId = NWK_CMD_REJOIN_REQUEST;
	CHECK(nwk_cmdBuild(p, &cmd) == 2 && p[0] == NWK_CMD_REJOIN_REQUEST);
	cmd.cmdId = NWK_CMD_ENDDEVTIMEOUT_REQUEST;
	cmd.endDevTimeoutReq.reqTimeoutEnum = 8;
	CHECK(nwk_cmdBuild(p, &cmd) == 3 && p[1] == 8 && p[2] == 0);
}

int main(void)
{
	lengths();
	own();
	return t_failed != 0;
}
