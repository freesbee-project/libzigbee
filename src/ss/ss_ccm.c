/* SPDX-License-Identifier: Apache-2.0 */
/* CCM* with L=2 and 13-octet nonce (ss.md 5.1; Annex A, B.1.2), the
 * Matyas-Meyer-Oseas hash (ss.md 5.2; B.1.3, B.6) and HMAC over it with a
 * 16-octet key (B.1.4). Only drv_aes_encrypt() is used as the block cipher.
 * No static storage and no heap: every call is reentrant. */

#include "tl_common.h"
#include "zb_common.h"
#include "drv_security.h"
#include "ss_hash.h"

#define CCM_BLOCK 16
#define CCM_NONCE_LEN 13 /* 15 - L */
#define CCM_FLAGS_CTR 0x01 /* Reserved 0, Adata 0, M 0, L-1 = 1 */

/* Octets of the input transformation that fit one block. */
typedef struct {
	u8 *key;
	u8 x[CCM_BLOCK];   /* CBC-MAC value X_i */
	u8 blk[CCM_BLOCK]; /* block being filled */
	u8 fill;
} ccm_mac_t;

/* M is 0 (no authentication field) or an even value 4..16 (A.2.2). */
static bool ccmMicValid(u8 M)
{
	return M == 0 || (M >= 4 && M <= 16 && (M & 1) == 0);
}

/* X = E(key, X ^ blk), blk complete. */
static void ccmMacBlock(ccm_mac_t *s)
{
	u8 t[CCM_BLOCK];
	u8 i;

	for (i = 0; i < CCM_BLOCK; i++) {
		t[i] = s->x[i] ^ s->blk[i];
	}
	drv_aes_encrypt(s->key, t, s->x);
	s->fill = 0;
}

static void ccmMacPut(ccm_mac_t *s, u8 v)
{
	s->blk[s->fill++] = v;
	if (s->fill == CCM_BLOCK) {
		ccmMacBlock(s);
	}
}

/* Zero-pads the current block, if it is partly filled (A.2.1 steps 3, 4). */
static void ccmMacPad(ccm_mac_t *s)
{
	while (s->fill != 0) {
		ccmMacPut(s, 0);
	}
}

/* Tag T over AuthData built from aStr and the plain mStr (A.2.1, A.2.2).
 * Only the first M octets of mac are meaningful. */
static void ccmMac(u8 *key, u8 M, u8 *iv, u8 *mStr, u16 mStrLen, u8 *aStr,
		   u8 aStrLen, u8 *mac)
{
	ccm_mac_t s;
	u8 i;
	u16 j;

	s.key = key;
	for (i = 0; i < CCM_BLOCK; i++) {
		s.x[i] = 0;
	}
	s.fill = 0;

	/* B0 = Flags || N || l(m), two octets for l(m). */
	ccmMacPut(&s, (u8)((aStrLen ? 0x40 : 0) | ((M ? (M - 2) / 2 : 0) << 3) |
			   (2 - 1)));
	for (i = 0; i < CCM_NONCE_LEN; i++) {
		ccmMacPut(&s, iv[i]);
	}
	ccmMacPut(&s, (u8)(mStrLen >> 8));
	ccmMacPut(&s, (u8)mStrLen);

	/* AddAuthData: L(a) = two octets, then a, padded. */
	if (aStrLen != 0) {
		ccmMacPut(&s, 0);
		ccmMacPut(&s, aStrLen);
		for (i = 0; i < aStrLen; i++) {
			ccmMacPut(&s, aStr[i]);
		}
		ccmMacPad(&s);
	}

	/* PlaintextData: m, padded. */
	for (j = 0; j < mStrLen; j++) {
		ccmMacPut(&s, mStr[j]);
	}
	ccmMacPad(&s);

	for (i = 0; i < CCM_BLOCK; i++) {
		mac[i] = s.x[i];
	}
}

/* Encryption transformation (A.2.3) on mStr in place, with the tag. The same
 * operation decrypts (A.3.1): tag holds T on entry and U after the encryption,
 * U on entry and T after the decryption. */
static void ccmCtr(u8 *key, u8 M, u8 *iv, u8 *mStr, u16 mStrLen, u8 *tag)
{
	u8 a[CCM_BLOCK];
	u8 s[CCM_BLOCK];
	u8 i;
	u16 ctr;
	u16 pos;
	u8 j;

	a[0] = CCM_FLAGS_CTR;
	for (i = 0; i < CCM_NONCE_LEN; i++) {
		a[1 + i] = iv[i];
	}

	/* S0 masks the tag. */
	a[14] = 0;
	a[15] = 0;
	drv_aes_encrypt(key, a, s);
	for (i = 0; i < M; i++) {
		tag[i] ^= s[i];
	}

	/* Ai for i = 1, 2, ... masks the message. */
	pos = 0;
	for (ctr = 1; pos < mStrLen; ctr++) {
		a[14] = (u8)(ctr >> 8);
		a[15] = (u8)ctr;
		drv_aes_encrypt(key, a, s);
		for (j = 0; j < CCM_BLOCK && pos < mStrLen; j++, pos++) {
			mStr[pos] ^= s[j];
		}
	}
}

u8 aes_ccmAuthTran(u8 M, u8 *key, u8 *iv, u8 *mStr, u16 mStrLen, u8 *aStr,
		   u8 aStrLen, u8 *result)
{
	u8 mac[CCM_BLOCK];
	u8 i;

	if (!ccmMicValid(M)) {
		return 0xFF;
	}
	ccmMac(key, M, iv, mStr, mStrLen, aStr, aStrLen, mac);
	for (i = 0; i < M; i++) {
		result[i] = mac[i];
	}
	return 0;
}

u8 aes_ccmEncTran(u8 M, u8 *key, u8 *iv, u8 *mStr, u16 mStrLen, u8 *aStr,
		  u8 aStrLen, u8 *result)
{
	if (!ccmMicValid(M)) {
		return 0xFF;
	}
	/* The encryption transformation does not cover aStr. */
	ccmCtr(key, M, iv, mStr, mStrLen, result);
	return 0;
}

u8 aes_ccmDecTran(u8 micLen, u8 *key, u8 *iv, u8 *mStr, u16 mStrLen, u8 *aStr,
		  u8 aStrLen, u8 *mic)
{
	if (!ccmMicValid(micLen)) {
		return 0xFF;
	}
	ccmCtr(key, micLen, iv, mStr, mStrLen, mic);
	return 0;
}

u8 aes_ccmDecAuthTran(u8 micLen, u8 *key, u8 *iv, u8 *mStr, u16 mStrLen,
		      u8 *aStr, u8 aStrLen, u8 *mic)
{
	u8 mac[CCM_BLOCK];
	u8 diff;
	u8 i;

	if (!ccmMicValid(micLen)) {
		return 0xFF;
	}
	ccmMac(key, micLen, iv, mStr, mStrLen, aStr, aStrLen, mac);
	diff = 0;
	for (i = 0; i < micLen; i++) {
		diff |= (u8)(mac[i] ^ mic[i]);
	}
	/* The data is left as it is: callers try further keys, and Green Power
	 * reports the payload as received. */
	return diff != 0 ? 0xFF : 0;
}

/* Matyas-Meyer-Oseas step (B.6): h = E(h, m) ^ m, m one block. */
static void mmoBlock(u8 *h, u8 *m)
{
	u8 t[CCM_BLOCK];
	u8 i;

	drv_aes_encrypt(h, m, t);
	for (i = 0; i < CCM_BLOCK; i++) {
		h[i] = t[i] ^ m[i];
	}
}

void ss_mmoHash(u8 *data, u8 len, u8 *result)
{
	/* Padding (B.6 step 1): 0x80, zeros up to 14 mod 16, then the length
	 * of the message in bits as a 16-bit integer. len <= 255 gives one
	 * or two tail blocks. */
	u8 tail[2 * CCM_BLOCK];
	u8 full;
	u8 rem;
	u8 total;
	u8 i;
	u16 bits;

	for (i = 0; i < CCM_BLOCK; i++) {
		result[i] = 0;
	}

	full = (u8)(len / CCM_BLOCK);
	for (i = 0; i < full; i++) {
		mmoBlock(result, data + i * CCM_BLOCK);
	}

	rem = (u8)(len - full * CCM_BLOCK);
	total = (rem <= 13) ? CCM_BLOCK : 2 * CCM_BLOCK;
	for (i = 0; i < rem; i++) {
		tail[i] = data[full * CCM_BLOCK + i];
	}
	tail[rem] = 0x80;
	for (i = (u8)(rem + 1); i < total - 2; i++) {
		tail[i] = 0;
	}
	bits = (u16)len << 3;
	tail[total - 2] = (u8)(bits >> 8);
	tail[total - 1] = (u8)bits;

	mmoBlock(result, tail);
	if (total == 2 * CCM_BLOCK) {
		mmoBlock(result, tail + CCM_BLOCK);
	}
}

void ss_keyedHash(const u8 *key, u8 input, u8 *out)
{
	/* HMAC (FIPS 198) with block size 16: ipad 0x36, opad 0x5C. The key
	 * is copied first, so out may overlap key. */
	u8 k[CCM_BLOCK];
	u8 buf[CCM_BLOCK + 1];
	u8 outer[2 * CCM_BLOCK];
	u8 inner[CCM_BLOCK];
	u8 i;

	for (i = 0; i < CCM_BLOCK; i++) {
		k[i] = key[i];
	}

	for (i = 0; i < CCM_BLOCK; i++) {
		buf[i] = k[i] ^ 0x36;
	}
	buf[CCM_BLOCK] = input;
	ss_mmoHash(buf, CCM_BLOCK + 1, inner);

	for (i = 0; i < CCM_BLOCK; i++) {
		outer[i] = k[i] ^ 0x5C;
		outer[CCM_BLOCK + i] = inner[i];
	}
	ss_mmoHash(outer, 2 * CCM_BLOCK, out);
}
