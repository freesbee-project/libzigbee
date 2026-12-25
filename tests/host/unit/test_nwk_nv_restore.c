/* SOURCES: src/nwk/nwk_nv.c src/common/zbi_le.c
 * ROLE: router */
/* Restore of the neighbour records (nwk-tables.md 4.4). Bit 7 of the flags is
 * not significant (4.1): existing builds write it 0, and nothing depends on it,
 * neither restore nor removal or replacement. */
#include "zbi.h"
#include "nwk_int.h"
#include "nwk_neighbor.h"
#include "nwk_addr_map.h"
#include "drv_nv.h"
#include "test.h"

int snprintf(char *, __SIZE_TYPE__, const char *, ...);

zb_info_t g_zbInfo;
const addrExt_t g_zero_addr;
const addrExt_t g_invalid_addr = {255, 255, 255, 255, 255, 255, 255, 255};

static char log_[1024];
static int len_;
#define LOG(...) (len_ += snprintf(log_ + len_, sizeof log_ - len_, __VA_ARGS__))

static u8 recs[16][12];
static u8 nRec;

/* short, extended (its first octet repeated), depth, relationship, type, rx */
static void put(u16 shortAddr, u8 ext, u8 depth, u8 rel, u8 type, u8 rx, u8 used)
{
	u8 *r = recs[nRec++];

	zbi_put16(r, shortAddr);
	memset(r + 2, ext, 8);
	r[10] = depth;
	r[11] = (u8)(rx | (type << 1) | (rel << 4) | (used ? 0x80 : 0));
}

static u8 gone[16];

nv_sts_t nv_flashReadByIndex(u8 m, u8 id, u8 sector, u16 idx, u16 len, u8 *buf)
{
	if (id != NV_ITEM_ADDRESS_FOR_NEIGHBOR || sector != 0 || idx >= nRec || gone[idx]) {
		return NV_ITEM_NOT_FOUND;
	}
	memcpy(buf, recs[idx], len);
	return NV_SUCC;
}

nv_sts_t nv_itemDeleteByIndex(u8 m, u8 id, u8 sector, u16 idx)
{
	gone[idx] = 1;
	return NV_SUCC;
}

nv_sts_t nv_flashWriteNew(u8 single, u16 m, u8 id, u16 len, u8 *buf)
{
	memcpy(recs[nRec++], buf, len);
	return NV_SUCC;
}

/* Records present with this short address. */
static int count(u16 shortAddr)
{
	int i, n = 0;

	for (i = 0; i < nRec; i++) {
		n += !gone[i] && zbi_get16(recs[i]) == shortAddr;
	}
	return n;
}

static void store(u16 shortAddr, u8 ext, u8 depth, u8 rel, u8 type, u8 rx)
{
	static zb_addrForNeighbor_t a;

	memset(&a, 0, sizeof a);
	a.shortAddr = shortAddr;
	memset(a.extAddr, ext, 8);
	a.depth = depth;
	a.relationship = rel;
	a.deviceType = type;
	a.rxOnWhileIdle = rx;
	nwk_nodeAddrInfoStore(&a);
}

u8 tl_idxByExtAddr(u16 *idx, addrExt_t ext)
{
	return ext[0] == 0x44 ? 0 : 1; /* 0x44 is in the map already */
}

zb_nwk_status_t tl_zbNwkAddrMapAdd(u16 shortAddr, addrExt_t ext, u16 *ref)
{
	LOG("map %04x %02x ", shortAddr, ext[0]);
	*ref = 5;
	return NWK_STATUS_SUCCESS;
}

tl_zb_normal_neighbor_entry_t *tl_zbNeighborTableUpdate(tl_zb_normal_neighbor_entry_t *e, u8 a)
{
	static tl_zb_normal_neighbor_entry_t kept;

	/* A full table from the depth 9 on. */
	LOG("add r%u t%u rx%u d%u i%u to%u ", e->relationship, e->deviceType, e->rxOnWhileIdle,
	    e->depth, e->addrmapIdx, e->devTimeout != 0 && e->devTimeout == e->timeoutCnt);
	kept = *e;
	return e->depth == 9 ? NULL : &kept;
}

void tl_zbNwkAddrMapDelete(u16 ref)
{
	LOG("unmap ");
}

tl_zb_normal_neighbor_entry_t *nwk_neTblGetByExtAddr(addrExt_t ext)
{
	return NULL;
}

int main(void)
{
	bool r;

	put(0x0002, 0x00, 2, NEIGHBOR_IS_PARENT, 1, 1, 1);  /* no address */
	put(0x0003, 0x13, 16, NEIGHBOR_IS_PARENT, 1, 1, 1); /* too deep */
	put(0xfffc, 0x14, 2, NEIGHBOR_IS_PARENT, 1, 1, 1);  /* no unicast */
	put(0x0005, 0x15, 2, NEIGHBOR_IS_PARENT, 2, 1, 1);  /* end device parent */
	put(0x0000, 0x16, 0, NEIGHBOR_IS_PARENT, 0, 1, 0);  /* the parent */
	put(0x0007, 0x17, 2, NEIGHBOR_IS_PARENT, 1, 1, 1);  /* second parent */
	put(0x0000, 0x18, 2, NEIGHBOR_IS_CHILD, 2, 0, 1);   /* child 0 */
	put(0x0009, 0x19, 2, NEIGHBOR_IS_CHILD, 1, 0, 1);   /* router child */
	put(0x000a, 0x1a, 2, NEIGHBOR_IS_SIBLING, 2, 0, 1); /* sibling */
	put(0x000b, 0x1b, 2, NEIGHBOR_IS_CHILD, 2, 0, 0);   /* a child */
	put(0x000c, 0x1c, 9, NEIGHBOR_IS_CHILD, 2, 0, 1);   /* table full */
	put(0x000d, 0x44, 9, NEIGHBOR_IS_CHILD, 2, 0, 1);   /* full, known */
	nwk_nvRestore();
	r = strcmp(log_, "map 0000 16 add r0 t0 rx1 d0 i5 to0 map 000b 1b add r1 t2 rx0 d2 i5 to1 "
			 "map 000c 1c add r1 t2 rx0 d9 i5 to1 unmap "
			 "map 000d 44 add r1 t2 rx0 d9 i5 to1 ") == 0;
	if (!r) {
		__builtin_printf("trace: %s\n", log_);
	}
	CHECK(r);

	/* The same record again is not written; a new short address for the
	 * device replaces the old record; a removal finds it. */
	{
		u8 had = nRec;
		zb_addrForNeighbor_t k;

		store(0x000b, 0x1b, 2, NEIGHBOR_IS_CHILD, 2, 0);
		CHECK(nRec == had && count(0x000b) == 1);
		store(0x001b, 0x1b, 2, NEIGHBOR_IS_CHILD, 2, 0);
		CHECK(count(0x000b) == 0 && count(0x001b) == 1);
		memset(&k, 0, sizeof k);
		memset(k.extAddr, 0x16, 8);
		k.relationship = NEIGHBOR_IS_PARENT;
		CHECK(nwk_nodeAddrInfoDelete(&k) == 0 && count(0x0000) == 1); /* child 0 stays */
	}
	return t_failed != 0;
}
