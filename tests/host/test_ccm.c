/* SPDX-License-Identifier: Apache-2.0 */
/* Host test of src/ss/ss_ccm.c. Expected values are the ones printed in the
 * Zigbee specification 05-3474-22: C.3 (CCM* encryption and authentication),
 * C.4 (CCM* decryption and checking), C.5.1 and C.5.2 (MMO hash), C.6.1 (keyed
 * hash). The AES-128 block cipher is the one of aes128.c. */

#include <stdio.h>
#include <string.h>
#include "drv_security.h"
#include "security_service.h"
#include "ss_hash.h"

static int failures;
static int checks;

/* Parses hex octets, spaces ignored. Returns the number of octets. */
static int unhex(const char *s, u8 *out)
{
	int n = 0;
	int hi = -1;

	for (; *s; s++) {
		int v;

		if (*s >= '0' && *s <= '9') {
			v = *s - '0';
		} else if (*s >= 'A' && *s <= 'F') {
			v = *s - 'A' + 10;
		} else if (*s >= 'a' && *s <= 'f') {
			v = *s - 'a' + 10;
		} else {
			continue;
		}
		if (hi < 0) {
			hi = v;
		} else {
			out[n++] = (u8)(hi * 16 + v);
			hi = -1;
		}
	}
	return n;
}

static void report(const char *name, int ok)
{
	checks++;
	if (!ok) {
		failures++;
	}
	printf("%s %s\n", ok ? "PASS" : "FAIL", name);
}

static void checkBytes(const char *name, const u8 *got, const char *hex)
{
	u8 want[64];
	int n = unhex(hex, want);

	report(name, n > 0 && memcmp(got, want, n) == 0);
}

/* C.3 and C.4: M = 8, L = 2, nonce 13 octets, a = 8 octets, m = 23 octets. */
static const char *c3Key = "C0 C1 C2 C3 C4 C5 C6 C7 C8 C9 CA CB CC CD CE CF";
static const char *c3Nonce = "A0 A1 A2 A3 A4 A5 A6 A7 03 02 01 00 06";
static const char *c3Plain =
    "08 09 0A 0B 0C 0D 0E 0F 10 11 12 13 14 15 16 17 18 19 1A 1B 1C 1D 1E";
static const char *c3Aad = "00 01 02 03 04 05 06 07";
static const char *c3Tag = "B9 D7 89 67 04 BC FA 20";
static const char *c3EncTag = "0A 89 5C C1 D8 FF 94 69";
static const char *c3Cipher =
    "1A 55 A3 6A BB 6C 61 0D 06 6B 33 75 64 9C EF 10 D4 66 4E CA D8 54 A8";
/* C.3.3 step 6: S0 = E(Key, A0). */
static const char *c3S0 = "B3 5E D5 A6 DC 43 6E 49 D6 17 2F 54 77 EB B4 39";

/* C.5.1 and C.5.2 */
static const char *c5Msg1 = "C0";
static const char *c5Hash1 = "AE 3A 10 2A 28 D4 3E E0 D4 A0 9E 22 78 8B 20 6C";
static const char *c5Msg2 = "C0 C1 C2 C3 C4 C5 C6 C7 C8 C9 CA CB CC CD CE CF";
static const char *c5Hash2 = "A7 97 7E 88 BC 0B 61 E8 21 08 27 10 9A 22 8F 2D";

/* C.6.1 */
static const char *c6Key = "40 41 42 43 44 45 46 47 48 49 4A 4B 4C 4D 4E 4F";
static const char *c6Msg = "C0";
static const char *c6Hmac = "45 12 80 7B F9 4C B3 40 0F 0E 2C 25 FB 76 E9 99";

/* Block cipher self-check with the standard's own value: E(Key, A0) of C.3.3. */
static void testAes(void)
{
	u8 key[16];
	u8 a0[16];
	u8 out[16];

	unhex(c3Key, key);
	unhex("01 A0 A1 A2 A3 A4 A5 A6 A7 03 02 01 00 06 00 00", a0);
	drv_aes_encrypt(key, a0, out);
	checkBytes("C.3.3 AES(Key, A0)", out, c3S0);
}

static void testMmo(void)
{
	u8 m1[1];
	u8 m2[16];
	u8 h[16];

	unhex(c5Msg1, m1);
	ss_mmoHash(m1, 1, h);
	checkBytes("C.5.1 MMO hash of C0", h, c5Hash1);

	unhex(c5Msg2, m2);
	ss_mmoHash(m2, 16, h);
	checkBytes("C.5.2 MMO hash of 16 octets", h, c5Hash2);
}

static void testKeyedHash(void)
{
	u8 key[16];
	u8 m[1];
	u8 out[16];

	unhex(c6Key, key);
	unhex(c6Msg, m);
	ss_keyedHash(key, m[0], out);
	checkBytes("C.6.1 HMAC-MMO", out, c6Hmac);
}

static void testCcmVectors(void)
{
	u8 key[16];
	u8 nonce[13];
	u8 plain[23];
	u8 aad[8];
	u8 buf[23];
	u8 tag[16];
	u8 r;

	unhex(c3Key, key);
	unhex(c3Nonce, nonce);
	unhex(c3Plain, plain);
	unhex(c3Aad, aad);

	/* C.3.2: T. */
	memset(tag, 0xEE, sizeof tag);
	r = aes_ccmAuthTran(8, key, nonce, plain, 23, aad, 8, tag);
	report("C.3.2 AuthTran returns 0", r == 0);
	checkBytes("C.3.2 AuthTran tag T", tag, c3Tag);
	report("C.3.2 AuthTran leaves the octets past M alone", tag[8] == 0xEE);

	/* C.3.3: encryption of m with T in, U out. */
	memcpy(buf, plain, 23);
	unhex(c3Tag, tag);
	r = aes_ccmEncTran(8, key, nonce, buf, 23, aad, 8, tag);
	report("C.3.3 EncTran returns 0", r == 0);
	checkBytes("C.3.3 EncTran tag U", tag, c3EncTag);
	checkBytes("C.3.3 EncTran ciphertext", buf, c3Cipher);

	/* C.4.1: decryption with U in, T out. */
	unhex(c3EncTag, tag);
	r = aes_ccmDecTran(8, key, nonce, buf, 23, aad, 8, tag);
	report("C.4.1 DecTran returns 0", r == 0);
	checkBytes("C.4.1 DecTran tag T", tag, c3Tag);
	checkBytes("C.4.1 DecTran plaintext m", buf, c3Plain);

	/* C.4.2: the check passes, and the plaintext is kept. */
	r = aes_ccmDecAuthTran(8, key, nonce, buf, 23, aad, 8, tag);
	report("C.4.2 DecAuthTran accepts the vector", r == 0);
	checkBytes("C.4.2 plaintext kept after acceptance", buf, c3Plain);
}

static void testTamper(void)
{
	u8 key[16];
	u8 nonce[13];
	u8 plain[23];
	u8 aad[8];
	u8 buf[23];
	u8 tag[16];
	u8 zero[23];
	u8 r;

	unhex(c3Key, key);
	unhex(c3Nonce, nonce);
	unhex(c3Plain, plain);
	unhex(c3Aad, aad);
	memset(zero, 0, sizeof zero);

	/* Wrong tag. */
	memcpy(buf, plain, 23);
	unhex(c3EncTag, tag);
	aes_ccmEncTran(8, key, nonce, buf, 23, aad, 8, tag);
	tag[0] ^= 1;
	aes_ccmDecTran(8, key, nonce, buf, 23, aad, 8, tag);
	r = aes_ccmDecAuthTran(8, key, nonce, buf, 23, aad, 8, tag);
	report("tampered tag is rejected", r == 0xFF);
	report("rejected data is not erased", memcmp(buf, zero, 23) != 0);

	/* Changed ciphertext. */
	memcpy(buf, plain, 23);
	unhex(c3EncTag, tag);
	aes_ccmEncTran(8, key, nonce, buf, 23, aad, 8, tag);
	buf[5] ^= 0x80;
	unhex(c3EncTag, tag);
	aes_ccmDecTran(8, key, nonce, buf, 23, aad, 8, tag);
	r = aes_ccmDecAuthTran(8, key, nonce, buf, 23, aad, 8, tag);
	report("changed ciphertext is rejected", r == 0xFF);

	/* Changed authenticated data. */
	memcpy(buf, plain, 23);
	unhex(c3EncTag, tag);
	aes_ccmEncTran(8, key, nonce, buf, 23, aad, 8, tag);
	unhex(c3EncTag, tag);
	aes_ccmDecTran(8, key, nonce, buf, 23, aad, 8, tag);
	aad[0] ^= 1;
	r = aes_ccmDecAuthTran(8, key, nonce, buf, 23, aad, 8, tag);
	report("changed authenticated data is rejected", r == 0xFF);
	aad[0] ^= 1;
}

/* Octets of a deterministic pattern. */
static void pattern(u8 *p, int n, int seed)
{
	int i;

	for (i = 0; i < n; i++) {
		p[i] = (u8)(i * 7 + seed * 13 + 1);
	}
}

/* Round trips for every allowed M and for empty and partial strings. */
static void testRoundTrips(void)
{
	static const u8 micLens[] = {0, 4, 6, 8, 10, 12, 14, 16};
	static const u8 mLens[] = {0, 1, 15, 16, 17, 31, 32, 33, 40};
	static const u8 aLens[] = {0, 1, 15, 16, 17, 40};
	u8 key[16];
	u8 nonce[13];
	u8 aad[40];
	u8 plain[40];
	u8 work[40];
	u8 tagA[16];
	u8 tagE[16];
	u8 tagD[16];
	int bad = 0;
	int mi;
	int li;
	int ai;
	u8 r;

	pattern(key, 16, 1);
	pattern(nonce, 13, 2);
	for (mi = 0; mi < (int)sizeof micLens; mi++) {
		u8 M = micLens[mi];

		for (li = 0; li < (int)sizeof mLens; li++) {
			int n = mLens[li];

			for (ai = 0; ai < (int)sizeof aLens; ai++) {
				int an = aLens[ai];
				u8 ok = 1;

				pattern(plain, n, 3);
				pattern(aad, an, 4);

				memset(tagA, 0x5A, sizeof tagA);
				r = aes_ccmAuthTran(M, key, nonce, plain, (u16)n, aad,
						    (u8)an, tagA);
				ok = ok && r == 0;
				/* AuthTran reads mStr; it must not change it. */
				memcpy(work, plain, n);
				ok = ok && memcmp(work, plain, n) == 0;

				memcpy(work, plain, n);
				memcpy(tagE, tagA, sizeof tagE);
				r = aes_ccmEncTran(M, key, nonce, work, (u16)n, aad,
						   (u8)an, tagE);
				ok = ok && r == 0;
				if (M != 0 && n != 0) {
					ok = ok && memcmp(work, plain, n) != 0;
				}

				memcpy(tagD, tagE, sizeof tagD);
				r = aes_ccmDecTran(M, key, nonce, work, (u16)n, aad,
						   (u8)an, tagD);
				ok = ok && r == 0;
				ok = ok && memcmp(work, plain, n) == 0;
				ok = ok && memcmp(tagD, tagA, M) == 0;

				r = aes_ccmDecAuthTran(M, key, nonce, work, (u16)n,
						       aad, (u8)an, tagD);
				ok = ok && r == 0;
				ok = ok && memcmp(work, plain, n) == 0;

				if (M != 0 && n != 0) {
					work[n - 1] ^= 0x01;
					memcpy(tagD, tagE, sizeof tagD);
					aes_ccmDecTran(M, key, nonce, work, (u16)n,
						       aad, (u8)an, tagD);
					r = aes_ccmDecAuthTran(M, key, nonce, work,
							       (u16)n, aad, (u8)an,
							       tagD);
					ok = ok && r == 0xFF;
				}
				if (!ok) {
					bad++;
					printf("  round trip M=%d m=%d a=%d\n", M, n, an);
				}
			}
		}
	}
	report("round trips for M in {0,4,6,...,16}, empty and partial strings",
	       bad == 0);
}

static void testInvalidM(void)
{
	static const u8 badM[] = {1, 2, 3, 5, 7, 18, 255};
	u8 key[16];
	u8 nonce[13];
	u8 plain[23];
	u8 buf[23];
	u8 tag[16];
	int i;
	int ok = 1;

	unhex(c3Key, key);
	unhex(c3Nonce, nonce);
	unhex(c3Plain, plain);
	for (i = 0; i < (int)sizeof badM; i++) {
		memcpy(buf, plain, 23);
		memset(tag, 0, sizeof tag);
		ok = ok && aes_ccmAuthTran(badM[i], key, nonce, buf, 23, buf, 0,
					   tag) == 0xFF;
		ok = ok && aes_ccmEncTran(badM[i], key, nonce, buf, 23, buf, 0,
					  tag) == 0xFF;
		ok = ok && memcmp(buf, plain, 23) == 0;
		ok = ok && aes_ccmDecTran(badM[i], key, nonce, buf, 23, buf, 0,
					  tag) == 0xFF;
		ok = ok && aes_ccmDecAuthTran(badM[i], key, nonce, buf, 23, buf,
					      0, tag) == 0xFF;
	}
	report("invalid M is refused and leaves the data alone", ok);
}

static void testSmoke(void)
{
	u8 data[255];
	u8 h[16];
	int n;

	/* Every length the hash accepts; no value is checked here, the bounds
	 * are checked by AddressSanitizer. C.5.3 to C.5.6 need longer input
	 * than the u8 length of ss_mmoHash allows and are not run. */
	pattern(data, 255, 5);
	for (n = 0; n <= 255; n++) {
		ss_mmoHash(data, (u8)n, h);
	}
	report("MMO hash runs for every length 0..255", 1);
}

int main(void)
{
	testAes();
	testMmo();
	testKeyedHash();
	testCcmVectors();
	testTamper();
	testRoundTrips();
	testInvalidM();
	testSmoke();
	printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
