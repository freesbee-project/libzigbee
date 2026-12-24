/* SPDX-License-Identifier: Apache-2.0 */
/* NWK and APS frame security (ss.md 6): the auxiliary header, the nonce, CCM*
 * in place, and the freshness rules of a neighbour (NWK) and of a unique pair
 * (APS). The keys and the counters are in ss_ib.c.
 *
 * In a transmitted auxiliary header the security level is 0; before any
 * cryptographic use it is 5 on both sides, and the header is authenticated
 * with that value (ss.md 6.1). */

#include "ss_int.h"
#include "security_service.h"
#include "aps_api.h"
#include "nwk_neighbor.h"
#include "nwk_addr_map.h"
#include "zdo_api.h"

#define SS_LEVEL               5
#define SS_SC_KEYID_SHIFT      3
#define SS_SC_KEYID_MASK       0x03
#define SS_SC_EXT              0x20
#define SS_NONCE_LEN           13
#define SS_APS_AUX_MIN         5
#define SS_FRAMECOUNT_MAX      0xFFFFFFFFul
#define SS_FRAMECOUNT_TC_LIMIT 0x80000000ul

/* Results of one candidate key in apsTry. */
#define APS_TRY_OK      0
#define APS_TRY_MIC     1
#define APS_TRY_COUNTER 2
#define APS_TRY_NOKEY   3

/* ---- helpers ----------------------------------------------------------- */

#if !ZB_COORDINATOR_ROLE
static bool fAddrEq(const u8 *a, const u8 *b)
{
	return memcmp(a, b, EXT_ADDR_LEN) == 0;
}
#endif

static bool fKeyIsZero(const u8 *k)
{
	u8 i;

	for (i = 0; i < CCM_KEY_SIZE; i++) {
		if (k[i] != 0) {
			return FALSE;
		}
	}
	return TRUE;
}

/* Nonce (ss.md 6.1): source IEEE address, frame counter, security control. */
static void nonceBuild(u8 *n, const u8 *ieee, u32 counter, u8 sc)
{
	memcpy(n, ieee, EXT_ADDR_LEN);
	zbi_put32(n + EXT_ADDR_LEN, counter);
	n[EXT_ADDR_LEN + 4] = sc;
}

/* Key of an APS frame from the link key (ss.md 5.3). */
static void apsDerive(u8 keyId, const u8 *base, u8 *key)
{
	if (keyId == SS_KEYID_KEY_TRANSPORT) {
		ss_keyedHash(base, SS_HASH_INPUT_TRANSPORT, key);
	} else if (keyId == SS_KEYID_KEY_LOAD) {
		ss_keyedHash(base, SS_HASH_INPUT_LOAD, key);
	} else {
		memcpy(key, base, CCM_KEY_SIZE);
	}
}

/* Newer key: the sequence number exceeds the active one by 1..127 modulo 256
 * (ss.md 6.2). */
static bool nwkKeyNewer(u8 seq, u8 active)
{
	u8 d = (u8)(seq - active);

	return d >= 1 && d <= 127;
}

#if ZB_COORDINATOR_ROLE
/* A counter above 0x80000000 asks the application to renew the key. */
static void tcCounterCheck(u32 counter)
{
	if (counter > SS_FRAMECOUNT_TC_LIMIT) {
		ss_tcFrameCntReached();
	}
}
#endif

/* ---- NWK (ss.md 6.2) ---------------------------------------------------- */

/* Finds the network key with sequence number seq; the active key first. An
 * empty slot never matches. */
static bool nwkSlotFor(u8 seq, u8 *slot)
{
	u8 i;
	u8 first = ss_ib.activeSecureMaterialIndex;

	for (i = 0; i < SECUR_N_SECUR_MATERIAL; i++) {
		u8 idx = (u8)(first ^ i);
		const ss_material_set_t *m = &ss_ib.nwkSecurMaterialSet[idx];

		if (!fKeyIsZero(m->key) && m->keySeqNum == seq) {
			*slot = idx;
			return TRUE;
		}
	}
	return FALSE;
}

/* The frame counter expected from a neighbour under a network key that its
 * neighbour entry no longer counts for: a key has its own counter per sender
 * (R22 4.3.1.2), and frames under the previous key are still accepted. The key
 * is told apart by its first octets, so nothing has to be cleared when the keys
 * change. When the table is full the oldest place is taken again. */
#if ZB_ED_ROLE
#define PREV_CNT_NUM 2 /* the parent */
#else
#define PREV_CNT_NUM 32
#endif
#define PREV_KEY_TAG 4

static struct {
	u8 ext[EXT_ADDR_LEN];
	u8 key[PREV_KEY_TAG];
	u32 expected; /* 0: the place is free */
} _attribute_aligned_(4) prevCnt[PREV_CNT_NUM];
static u8 prevNext;

static u8 prevFind(const u8 *ext, const u8 *key)
{
	u8 i;

	for (i = 0; i < PREV_CNT_NUM; i++) {
		if (prevCnt[i].expected != 0 && memcmp(prevCnt[i].ext, ext, EXT_ADDR_LEN) == 0 &&
		    memcmp(prevCnt[i].key, key, PREV_KEY_TAG) == 0) {
			break;
		}
	}
	return i;
}

static void prevSet(const u8 *ext, const u8 *key, u32 expected)
{
	u8 i = prevFind(ext, key);

	if (i == PREV_CNT_NUM) {
		i = prevNext;
		prevNext = (u8)((prevNext + 1) % PREV_CNT_NUM);
		memcpy(prevCnt[i].ext, ext, EXT_ADDR_LEN);
		memcpy(prevCnt[i].key, key, PREV_KEY_TAG);
	}
	prevCnt[i].expected = expected;
}

bool ss_nwkSecure(u8 *frame, u8 hdrLen, u8 payloadLen)
{
	u8 *aux = frame + hdrLen;
	u8 *payload = aux + SS_NWK_AUX_LEN;
	u8 *mic = payload + payloadLen;
	const ss_material_set_t *m = &ss_ib.nwkSecurMaterialSet[ss_ib.activeSecureMaterialIndex];
	u8 sc = (u8)((SS_SECUR_NWK_KEY << SS_SC_KEYID_SHIFT) | SS_SC_EXT);
	u8 aadLen = (u8)(hdrLen + SS_NWK_AUX_LEN);
	u8 nonce[SS_NONCE_LEN];
	u32 counter;
	u8 sts;

	if (fKeyIsZero(m->key)) {
		return FALSE;
	}
	if (!ss_frameCounterTake(&counter)) {
		return FALSE;
	}

	aux[0] = sc;
	zbi_put32(aux + 1, counter);
	memcpy(aux + 5, g_zbNIB.ieeeAddr, EXT_ADDR_LEN);
	aux[13] = m->keySeqNum;

	nonceBuild(nonce, g_zbNIB.ieeeAddr, counter, (u8)(sc | SS_LEVEL));
	aux[0] = (u8)(sc | SS_LEVEL);
	sts = aes_ccmAuthTran(SS_MIC_LEN, (u8 *)m->key, nonce, payload, payloadLen, frame, aadLen,
			      mic);
	if (sts == 0) {
		sts = aes_ccmEncTran(SS_MIC_LEN, (u8 *)m->key, nonce, payload, payloadLen, frame,
				     aadLen, mic);
	}
	aux[0] = sc; /* transmitted with level 0 */
	return sts == 0;
}

/* NWK status to ZDO (ss.md 6.2). NWK takes ownership of the buffer it is
 * given: a new one is allocated here, and nothing is sent when none is free. */
static void nwkStatusInd(u16 nwkAddr, nwk_statusCode_t code)
{
	zb_buf_t *b = zb_buf_allocate();

	if (b != NULL) {
		tl_zbNwkNlmeNwkStatusInd(b, nwkAddr, code);
	}
}

bool ss_nwkUnsecure(zb_buf_t *buf, u8 *frame, u8 hdrLen, u8 *len, u16 macSrc)
{
	u8 total = *len;
	u8 *aux = frame + hdrLen;
	u8 *payload = aux + SS_NWK_AUX_LEN;
	u8 aadLen = (u8)(hdrLen + SS_NWK_AUX_LEN);
	tl_zb_normal_neighbor_entry_t *e;
	u8 sc;
	u8 keyId;
	u8 seq;
	u8 slot;
	u32 counter;
	u8 nonce[SS_NONCE_LEN];
	u8 *mic;
	u16 payloadLen;
	const u8 *key;
	u32 expected = 0;
	bool active;

	if (total < (u8)(aadLen + SS_MIC_LEN)) {
		g_sysDiags.nwkDecryptFailures++;
		zb_buf_free(buf);
		return FALSE;
	}
	sc = aux[0];
	keyId = (u8)((sc >> SS_SC_KEYID_SHIFT) & SS_SC_KEYID_MASK);
	if ((sc & SS_SC_EXT) == 0 || keyId != SS_SECUR_NWK_KEY) {
		g_sysDiags.nwkDecryptFailures++;
		zb_buf_free(buf);
		return FALSE;
	}

	counter = zbi_get32(aux + 1);
	/* The sender is the device the nonce names (R22 4.3.1.2): the MAC
	 * source is outside the MIC and anyone may set it. */
	e = nwk_neTblGetByExtAddr(aux + 5);
	seq = aux[13];

	if (counter == SS_FRAMECOUNT_MAX) {
		g_sysDiags.nwkFCFailure++;
		if (e != NULL) {
			e->frameCounterFailCnt++;
		}
		nwkStatusInd(macSrc, NWK_COMMAND_STATUS_BAD_FRAME_COUNTER);
		zb_buf_free(buf);
		return FALSE;
	}
	if (!nwkSlotFor(seq, &slot)) {
		g_sysDiags.nwkDecryptFailures++;
		/* A key that was broadcast and not adopted on purpose is now in
		 * use: rejoin the Trust Center (ss.md 8.1). */
		ss_nwkKeyRotationSeen();
		nwkStatusInd(macSrc, NWK_COMMAND_STATUS_BAD_KEY_SEQUENCE_NUMBER);
		zb_buf_free(buf);
		return FALSE;
	}

	/* The expected counter belongs to the key it was set under: the entry
	 * holds that of one key, the table that of the previous one. */
	active = (slot == ss_ib.activeSecureMaterialIndex);
	key = ss_ib.nwkSecurMaterialSet[slot].key;
	if (e != NULL) {
		if (e->keySeqNum == seq) {
			expected = e->incomingFrameCnt;
		} else if (!active) {
			u8 i = prevFind(aux + 5, key);

			expected = i < PREV_CNT_NUM ? prevCnt[i].expected : 0;
		}
	}
	if (counter < expected) {
		g_sysDiags.nwkFCFailure++;
		e->frameCounterFailCnt++;
		nwkStatusInd(macSrc, NWK_COMMAND_STATUS_BAD_FRAME_COUNTER);
		zb_buf_free(buf);
		return FALSE;
	}

	mic = frame + total - SS_MIC_LEN;
	payloadLen = (u16)(total - aadLen - SS_MIC_LEN);
	nonceBuild(nonce, aux + 5, counter, (u8)(sc | SS_LEVEL));
	aux[0] = (u8)(sc | SS_LEVEL);
	/* Decrypt in place, then check the tag, which DecTran leaves in mic. */
	aes_ccmDecTran(SS_MIC_LEN, ss_ib.nwkSecurMaterialSet[slot].key, nonce, payload, payloadLen,
		       frame, aadLen, mic);
	if (aes_ccmDecAuthTran(SS_MIC_LEN, ss_ib.nwkSecurMaterialSet[slot].key, nonce, payload,
			       payloadLen, frame, aadLen, mic) != 0) {
		g_sysDiags.nwkDecryptFailures++;
		zb_buf_free(buf);
		return FALSE;
	}

	/* Verified. */
	if (!active) {
		if (!nwkKeyNewer(seq, ss_ib.activeKeySeqNum)) {
			/* Previous key: accepted, its own counter moves. */
			if (e != NULL) {
				e->age = 0;
				if (e->keySeqNum == seq) {
					e->incomingFrameCnt = counter + 1;
				} else {
					prevSet(aux + 5, key, counter + 1);
				}
			}
			*len = (u8)(total - SS_MIC_LEN);
			return TRUE;
		}
		ss_nwkKeySwitch();
	}
	if (e != NULL) {
		u8 old;

		/* The counter of the key the neighbour leaves is kept. */
		if (e->keySeqNum != seq && e->incomingFrameCnt != 0 &&
		    nwkSlotFor(e->keySeqNum, &old)) {
			prevSet(aux + 5, ss_ib.nwkSecurMaterialSet[old].key, e->incomingFrameCnt);
		}
		e->incomingFrameCnt = counter + 1;
		e->keySeqNum = seq;
		e->age = 0;
	}
#if ZB_COORDINATOR_ROLE
	tcCounterCheck(counter);
#endif
#if !ZB_ED_ROLE
	if (e != NULL && e->relationship == NEIGHBOR_IS_UNAUTH_CHILD) {
		nwk_neighborAuthenticated(e);
	}
#endif
	*len = (u8)(total - SS_MIC_LEN);
	return TRUE;
}

/* ---- APS (ss.md 6.3, 6.4) ---------------------------------------------- */

bool ss_apsSecure(u8 *apdu, u8 hdrLen, u8 payloadLen, const u8 *dst, u8 keyId, bool extNonce)
{
	u8 auxLen = SS_APS_AUX_LEN(keyId, extNonce);
	u8 *aux = apdu + hdrLen;
	u8 *payload = aux + auxLen;
	u8 *mic = payload + payloadLen;
	u8 aadLen = (u8)(hdrLen + auxLen);
	u8 base[CCM_KEY_SIZE];
	u8 key[CCM_KEY_SIZE];
	u8 nonce[SS_NONCE_LEN];
	u8 sc;
	u32 counter;
	bool unique;
	u8 sts;

	/* Without a security level no APS security is applied (ss.md 6.3). */
	if (ss_ib.securityLevel == 0) {
		return FALSE;
	}
	if (keyId != SS_KEYID_DATA && keyId != SS_KEYID_KEY_TRANSPORT &&
	    keyId != SS_KEYID_KEY_LOAD) {
		return FALSE;
	}
	if (!ss_linkKeyFor(dst, base, &unique) || fKeyIsZero(base)) {
		return FALSE;
	}
	apsDerive(keyId, base, key);
	if (!ss_frameCounterTake(&counter)) {
		return FALSE;
	}

	sc = (u8)((keyId << SS_SC_KEYID_SHIFT) | (extNonce ? SS_SC_EXT : 0));
	aux[0] = sc;
	zbi_put32(aux + 1, counter);
	if (extNonce) {
		memcpy(aux + 5, g_zbNIB.ieeeAddr, EXT_ADDR_LEN);
	}

	/* The nonce always carries the own address, also when it is not sent. */
	nonceBuild(nonce, g_zbNIB.ieeeAddr, counter, (u8)(sc | SS_LEVEL));
	aux[0] = (u8)(sc | SS_LEVEL);
	sts = aes_ccmAuthTran(SS_MIC_LEN, key, nonce, payload, payloadLen, apdu, aadLen, mic);
	if (sts == 0) {
		sts = aes_ccmEncTran(SS_MIC_LEN, key, nonce, payload, payloadLen, apdu, aadLen,
				     mic);
	}
	aux[0] = sc;
	return sts == 0;
}

/* One candidate key of a received APS frame. On a MIC failure the payload and
 * the tag are returned to their received form, so the next candidate starts
 * from the same ciphertext. */
static u8 apsTry(const u8 *base, u8 keyId, bool unique, u32 expected, u32 counter, const u8 *srcExt,
		 u8 sc, u8 *apdu, u8 aadLen, u8 *payload, u8 payloadLen, u8 *mic)
{
	u8 key[CCM_KEY_SIZE];
	u8 nonce[SS_NONCE_LEN];

	if (fKeyIsZero(base)) {
		return APS_TRY_NOKEY;
	}
	if (unique && counter < expected) {
		return APS_TRY_COUNTER;
	}
	apsDerive(keyId, base, key);
	nonceBuild(nonce, srcExt, counter, sc);
	aes_ccmDecTran(SS_MIC_LEN, key, nonce, payload, payloadLen, apdu, aadLen, mic);
	if (aes_ccmDecAuthTran(SS_MIC_LEN, key, nonce, payload, payloadLen, apdu, aadLen, mic) ==
	    0) {
		return APS_TRY_OK;
	}
	/* Undo: encrypting the plain payload with the tag T restores the
	 * received payload and the received tag U (CCM* is an involution). */
	aes_ccmEncTran(SS_MIC_LEN, key, nonce, payload, payloadLen, apdu, aadLen, mic);
	return APS_TRY_MIC;
}

/* Results of a verified frame: payload length, auxiliary header length and
 * the key used. */
static bool apsAccept(ss_apsSecInfo_t *info, const u8 *srcExt, u8 keyId, bool unique, u8 *len,
		      u16 payloadLen, u8 *auxLen, u8 al)
{
	*len = (u8)payloadLen;
	*auxLen = al;
	memcpy(info->srcExt, srcExt, EXT_ADDR_LEN);
	info->keyId = keyId;
	info->uniqueKey = unique;
	info->pendingKey = FALSE;
	return TRUE;
}

bool ss_apsUnsecure(u8 *apdu, u8 hdrLen, u8 *len, u16 srcShort, u8 *auxLen, ss_apsSecInfo_t *info)
{
	u8 total = *len;
	u8 *aux = apdu + hdrLen;
	u8 sc;
	u8 keyId;
	u8 al;
	u8 aadLen;
	u32 counter;
	addrExt_t srcExt;
	u16 idx;
	u16 payloadLen;
	u8 *payload;
	u8 *mic;
	u8 sc5;
	u8 r;
	ss_dev_pair_set_t pair;
	bool havePair;
	bool uniq;
#if !ZB_COORDINATOR_ROLE
	ss_dev_pair_set_t *pend;
	tl_zb_normal_neighbor_entry_t *par;
	addrExt_t parentExt;
#endif

	if (total < (u8)(hdrLen + SS_APS_AUX_MIN + SS_MIC_LEN)) {
		return FALSE;
	}
	sc = aux[0];
	keyId = (u8)((sc >> SS_SC_KEYID_SHIFT) & SS_SC_KEYID_MASK);
	if (keyId == SS_SECUR_NWK_KEY) {
		return FALSE;
	}
	al = SS_APS_AUX_LEN(keyId, (sc & SS_SC_EXT) != 0);
	if (total < (u8)(hdrLen + al + SS_MIC_LEN)) {
		return FALSE;
	}
	counter = zbi_get32(aux + 1);
	if (counter == SS_FRAMECOUNT_MAX) {
		return FALSE;
	}
	if ((sc & SS_SC_EXT) != 0) {
		memcpy(srcExt, aux + 5, EXT_ADDR_LEN);
	} else if (tl_zbExtAddrByShortAddr(srcShort, srcExt, &idx) != 0) {
		/* Without the address in the frame the nonce cannot be built. */
		return FALSE;
	}

	aadLen = (u8)(hdrLen + al);
	payload = apdu + aadLen;
	mic = apdu + total - SS_MIC_LEN;
	payloadLen = (u16)(total - aadLen - SS_MIC_LEN);
	sc5 = (u8)(sc | SS_LEVEL);
	aux[0] = sc5;

	/* Stored pair, by the preference of ss.md 4.2. */
	havePair = (ss_devKeyPairFind(srcExt, &pair) == NV_SUCC);

#if ZB_COORDINATOR_ROLE
	/* A unique TC link key admits only devices with a unique pair. */
	if (ss_ib.tcLinkKeyType == SS_UNIQUE_LINK_KEY &&
	    !(havePair && pair.apsLinkKeyType == SS_UNIQUE_LINK_KEY)) {
		g_sysDiags.apsUnauthorizedKey++;
		return FALSE;
	}
#else
	/* Key under negotiation first, then the stored pair. */
	pend = ss_pendingKey(srcExt);
	if (pend != NULL) {
		r = apsTry(pend->linkKey, keyId, TRUE, pend->incomingFrameCounter, counter, srcExt,
			   sc5, apdu, aadLen, payload, (u8)payloadLen, mic);
		if (r == APS_TRY_COUNTER) {
			g_sysDiags.apsFCFailure++;
			return FALSE;
		}
		if (r == APS_TRY_OK) {
			pend->incomingFrameCounter = counter + 1;
			apsAccept(info, srcExt, keyId, TRUE, len, payloadLen, auxLen, al);
			info->pendingKey = TRUE;
			return TRUE;
		}
	}
#endif

	if (havePair) {
		uniq = pair.apsLinkKeyType == SS_UNIQUE_LINK_KEY;
		r = apsTry(pair.linkKey, keyId, uniq, pair.incomingFrameCounter, counter, srcExt,
			   sc5, apdu, aadLen, payload, (u8)payloadLen, mic);
		if (r == APS_TRY_COUNTER) {
			g_sysDiags.apsFCFailure++;
			return FALSE;
		}
		if (r == APS_TRY_OK) {
			if (uniq) {
				ss_pairCounterSet(srcExt, counter + 1);
			}
			return apsAccept(info, srcExt, keyId, uniq, len, payloadLen, auxLen, al);
		}
		/* A verified key of this pair is the only one for the source:
		 * no global key is tried after it (R22 4.4.1.2 step 3). */
		if (uniq && pair.keyAttr == SS_VERIFIED_KEY) {
			g_sysDiags.apsDecryptFailures++;
			return FALSE;
		}
	}

#if !ZB_COORDINATOR_ROLE
	/* While joining, the distributed link key of a parent that is itself the
	 * securing device, not the coordinator (ss.md 6.4). */
	par = nwk_neTblGetByShortAddr(srcShort);
	if (!aps_ib.aps_authenticated && srcShort != 0x0000 && par != NULL &&
	    par->relationship == NEIGHBOR_IS_PARENT) {
		tl_zbExtAddrByIdx(par->addrmapIdx, parentExt);
		if (fAddrEq(parentExt, srcExt)) {
			r = apsTry(ss_ib.distributeLinkKey, keyId, FALSE, 0, counter, srcExt, sc5,
				   apdu, aadLen, payload, (u8)payloadLen, mic);
			if (r == APS_TRY_OK) {
				return apsAccept(info, srcExt, keyId, FALSE, len, payloadLen,
						 auxLen, al);
			}
		}
	}
#endif

	/* The TC link key. A unique one is refused above on the coordinator. */
#if ZB_COORDINATOR_ROLE
	if (ss_ib.tcLinkKeyType == SS_GLOBAL_LINK_KEY)
#endif
	{
		r = apsTry(ss_ib.tcLinkKey, keyId, FALSE, 0, counter, srcExt, sc5, apdu, aadLen,
			   payload, (u8)payloadLen, mic);
		if (r == APS_TRY_OK) {
			return apsAccept(info, srcExt, keyId, FALSE, len, payloadLen, auxLen, al);
		}
	}

#if !ZB_COORDINATOR_ROLE
	/* Public link keys of ss.md 3.3: only before authentication, and only
	 * when ss_pubLinkKeySelect permits them. A verified one becomes the TC
	 * link key or the distributed one, and reserved records which. */
	/* Not after a Trust Center rejoin, which also clears the
	 * authentication: the device has its keys then (ss.md 3.3). */
	if (!aps_ib.aps_authenticated && is_device_factory_new()) {
		u8 mask = ss_pubLinkKeyMask();
		bool distributed = ss_securityModeIsDistributed();

		if (!distributed && (mask & LINKKEY_MASTER_KEY_EN)) {
			r = apsTry(tcLinkKeyCentralDefault, keyId, FALSE, 0, counter, srcExt, sc5,
				   apdu, aadLen, payload, (u8)payloadLen, mic);
			if (r == APS_TRY_OK) {
				ss_ib.tcLinkKey = (u8 *)tcLinkKeyCentralDefault;
				SSIB_GLK_FLAG_SET(SS_GLB_LK_TC_DEFAULT);
				return apsAccept(info, srcExt, keyId, FALSE, len, payloadLen,
						 auxLen, al);
			}
		}
		/* The mode of the network is learnt from this very key: behind
		 * a parent that is not the coordinator it may be distributed. */
		if (distributed || srcShort != 0x0000) {
			if (mask & LINKKEY_MASTER_KEY_EN) {
				r = apsTry(linkKeyDistributedMaster, keyId, FALSE, 0, counter,
					   srcExt, sc5, apdu, aadLen, payload, (u8)payloadLen, mic);
				if (r == APS_TRY_OK) {
					ss_ib.distributeLinkKey = (u8 *)linkKeyDistributedMaster;
					SSIB_GLK_FLAG_SET(SS_GLB_LK_MASTER);
					return apsAccept(info, srcExt, keyId, FALSE, len,
							 payloadLen, auxLen, al);
				}
			}
			if (mask & LINKKEY_CERTIFICATION_KEY_EN) {
				r = apsTry(linkKeyDistributedCertification, keyId, FALSE, 0,
					   counter, srcExt, sc5, apdu, aadLen, payload,
					   (u8)payloadLen, mic);
				if (r == APS_TRY_OK) {
					ss_ib.distributeLinkKey =
						(u8 *)linkKeyDistributedCertification;
					SSIB_GLK_FLAG_SET(SS_GLB_LK_CERTIFICATION);
					return apsAccept(info, srcExt, keyId, FALSE, len,
							 payloadLen, auxLen, al);
				}
			}
		}
	}
#endif

	g_sysDiags.apsDecryptFailures++;
	return FALSE;
}
