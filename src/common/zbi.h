/* SPDX-License-Identifier: Apache-2.0 */
/* Stack internal: basics every module includes first. */
#ifndef ZBI_H
#define ZBI_H

#include "tl_common.h"
#include "zb_common.h"
#include "tl_zb_mac.h"
#include "nwk_ctx.h"
#include "aps_api.h"
#include "security_service.h"
#include "zdo_api.h"

/* The library defines these objects, so it can align them. With -fpack-struct
 * the compiler otherwise reads every member of an SDK type byte by byte. */
extern zb_info_t g_zbInfo _attribute_aligned_(4);
extern nwk_ctx_t g_zbNwkCtx _attribute_aligned_(4);
extern tl_zb_mac_ctx_t g_zbMacCtx _attribute_aligned_(4);
extern aps_pib_attributes_t aps_ib _attribute_aligned_(4);
extern ss_info_base_t ss_ib _attribute_aligned_(4);
extern zdo_attrCfg_t zdo_cfg_attributes _attribute_aligned_(4);

/* ZB_ROUTER_ROLE is set for the router and the coordinator library,
 * ZB_COORDINATOR_ROLE for the coordinator, ZB_ED_ROLE for the end device.
 * The application's stack_cfg.h derives these from COORDINATOR / ROUTER /
 * END_DEVICE, so CMakeLists.txt does not list ZB_ROUTER_ROLE itself. */

#define ZBI_ADDR_NONE       0xffffu /* no short address / no parent */
#define ZBI_ADDR_UNASSIGNED 0xfffeu
#define ZBI_IS_UNICAST(a)   ((u16)(a) < 0xfff8u)

/* Little-endian access to frames; p need not be aligned. */
static inline u16 zbi_get16(const u8 *p)
{
	return (u16)(p[0] | ((u16)p[1] << 8));
}

static inline u32 zbi_get32(const u8 *p)
{
	return (u32)zbi_get16(p) | ((u32)zbi_get16(p + 2) << 16);
}

static inline u8 *zbi_put16(u8 *p, u16 v)
{
	p[0] = (u8)v;
	p[1] = (u8)(v >> 8);
	return p + 2;
}

static inline u8 *zbi_put32(u8 *p, u32 v)
{
	return zbi_put16(zbi_put16(p, (u16)v), (u16)(v >> 16));
}

/* One-second service (common.md 5). */
void zbi_secondClockStart(void); /* idempotent; os_init calls it */
u32 zbi_uptimeSeconds(void);     /* saturating */

#endif /* ZBI_H */
