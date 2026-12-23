/* SPDX-License-Identifier: Apache-2.0 */
/* Host test only: plain AES-128 block encryption, the stand-in for
 * drv_aes_encrypt(). Not part of the library. The S-box is derived at run
 * time from the field inverse and the affine map (FIPS 197 5.1.1). */

#include <string.h>
#include "drv_security.h"

static u8 sbox[256];
static int sboxReady;

static u8 rotl8(u8 x, int s)
{
	return (u8)((x << s) | (x >> (8 - s)));
}

static void sboxInit(void)
{
	unsigned int p = 1;
	unsigned int q = 1;
	int first = 1;

	/* p runs through all non-zero elements by multiplication by 3, q by
	 * its inverse (division by 3). */
	while (first || p != 1) {
		first = 0;
		p = (p ^ (p << 1) ^ ((p & 0x80) ? 0x1B : 0)) & 0xFF;
		q ^= q << 1;
		q ^= q << 2;
		q ^= q << 4;
		q &= 0xFF;
		if (q & 0x80) {
			q ^= 0x09;
		}
		sbox[p] = (u8)(q ^ rotl8((u8)q, 1) ^ rotl8((u8)q, 2) ^
			       rotl8((u8)q, 3) ^ rotl8((u8)q, 4) ^ 0x63);
	}
	sbox[0] = 0x63;
	sboxReady = 1;
}

static u8 xtime(u8 x)
{
	return (u8)((x << 1) ^ ((x & 0x80) ? 0x1B : 0));
}

/* 176 octets: 11 round keys. */
static void expandKey(const u8 *key, u8 *rk)
{
	u8 rcon = 1;
	u8 t[4];
	int i;
	int j;

	memcpy(rk, key, 16);
	for (i = 4; i < 44; i++) {
		for (j = 0; j < 4; j++) {
			t[j] = rk[4 * (i - 1) + j];
		}
		if (i % 4 == 0) {
			u8 first = t[0];

			t[0] = (u8)(sbox[t[1]] ^ rcon);
			t[1] = sbox[t[2]];
			t[2] = sbox[t[3]];
			t[3] = sbox[first];
			rcon = xtime(rcon);
		}
		for (j = 0; j < 4; j++) {
			rk[4 * i + j] = (u8)(rk[4 * (i - 4) + j] ^ t[j]);
		}
	}
}

static void addRoundKey(u8 *s, const u8 *rk)
{
	int i;

	for (i = 0; i < 16; i++) {
		s[i] ^= rk[i];
	}
}

static void subBytes(u8 *s)
{
	int i;

	for (i = 0; i < 16; i++) {
		s[i] = sbox[s[i]];
	}
}

/* State is column-major: s[r + 4c]. Row r moves left by r. */
static void shiftRows(u8 *s)
{
	u8 t[16];
	int r;
	int c;

	for (r = 0; r < 4; r++) {
		for (c = 0; c < 4; c++) {
			t[r + 4 * c] = s[r + 4 * ((c + r) % 4)];
		}
	}
	memcpy(s, t, 16);
}

static void mixColumns(u8 *s)
{
	int c;

	for (c = 0; c < 4; c++) {
		u8 *a = s + 4 * c;
		u8 a0 = a[0];
		u8 a1 = a[1];
		u8 a2 = a[2];
		u8 a3 = a[3];

		a[0] = (u8)(xtime(a0) ^ (xtime(a1) ^ a1) ^ a2 ^ a3);
		a[1] = (u8)(a0 ^ xtime(a1) ^ (xtime(a2) ^ a2) ^ a3);
		a[2] = (u8)(a0 ^ a1 ^ xtime(a2) ^ (xtime(a3) ^ a3));
		a[3] = (u8)((xtime(a0) ^ a0) ^ a1 ^ a2 ^ xtime(a3));
	}
}

void drv_aes_encrypt(u8 *key, u8 *plain, u8 *result)
{
	u8 rk[176];
	u8 s[16];
	int round;

	if (!sboxReady) {
		sboxInit();
	}
	expandKey(key, rk);
	memcpy(s, plain, 16);
	addRoundKey(s, rk);
	for (round = 1; round <= 10; round++) {
		subBytes(s);
		shiftRows(s);
		if (round != 10) {
			mixColumns(s);
		}
		addRoundKey(s, rk + 16 * round);
	}
	memcpy(result, s, 16);
}
