/* SPDX-License-Identifier: Apache-2.0 */
/* Internal to ZDO. Files:
 *   zdo.c        zdo_init, attributes, callback tables
 *   zdo_mgr.c    network manager: formation, discovery, join, rejoin, start
 *   zdo_leave.c  leave, forgetting devices, NWK status, ED polling
 *   zdp_client.c zdo_send_req, callback matching, announcements
 *   zdp_server.c address, descriptor, endpoint and match requests, bind
 *   zdp_mgmt.c   management requests, device and parent announcements */
#ifndef ZDO_INT_H
#define ZDO_INT_H

#include "zbi.h"
#include "zdo_api.h"
#include "zdp.h"
#include "zdo_if.h"
#include "nwk_if.h"
#include "ss_if.h"

u8 zdp_seqNext(void); /* the one ZDP transaction sequence number */
/* Send a ZDP frame whose payload starts with the sequence number. */
bool zdp_frameSend(u16 dst, u16 cluster, const u8 *payload, u8 len);
/* Cancel every network manager procedure and timer (leave, reset). */
void zdo_mgrAbort(void);
void zdo_devAnnounce(void);
void zdo_pollStop(void);
/* Count of consecutive parent failures; NWK status 0x09. */
void zdo_parentFailure(void);
void zdo_parentOk(void);
void zdo_parentAnnceStart(void);

#endif /* ZDO_INT_H */
