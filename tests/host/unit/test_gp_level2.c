/* SOURCES: src/gp/gp_sec.c src/ss/ss_ccm.c tests/host/aes128.c
 * ROLE: router */
/* Green Power security level 2: the frame is authenticated only, its MIC is
 * sent encrypted (gp.md 8, CCM* of R22 Annex A). */
#include "zbi.h"
#include "gp_sec.h"
#include "test.h"

u8 aes_ccmAuthTran(u8 M, u8 *key, u8 *iv, u8 *mStr, u16 mStrLen, u8 *aStr, u8 aStrLen, u8 *result);
u8 aes_ccmEncTran(u8 M, u8 *key, u8 *iv, u8 *mStr, u16 mStrLen, u8 *aStr, u8 aStrLen, u8 *result);

int main(void)
{
	u8 key[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
	/* SrcID 0x12345678, counter 0x0a, payload of a toggle command. */
	u8 a[] = {0x8c, 0x10, 0x78, 0x56, 0x34, 0x12, 0x0a, 0, 0, 0, 0x22, 0x55};
	u8 nonce[13] = {0x78, 0x56, 0x34, 0x12, 0x78, 0x56, 0x34, 0x12, 0x0a, 0, 0, 0, 0x05};
	u8 payload[2] = {0x22, 0x55};
	u8 none = 0;
	u8 tag[4];
	gpdId_t id;
	gp_nwkHdrFrameCtrl_t fc;
	gp_extNwkFrameCtrl_t ext;
	u32 mic;

	memset(&id, 0, sizeof id);
	id.srcId = 0x12345678;

	/* The header octets as the module builds them. */
	fc = gpNwkHdrFrameCtrlBuild(GP_NWK_FRAME_TYPE_DATA, FALSE, GP_APP_ID_SRC_ID,
				    GP_SEC_LEVEL_4BFC_4BMIC, 0, FALSE, FALSE, &ext);
	memcpy(&a[0], &fc, 1);
	memcpy(&a[1], &ext, 1);

	aes_ccmAuthTran(4, key, nonce, &none, 0, a, sizeof a, tag);
	aes_ccmEncTran(4, key, nonce, &none, 0, a, sizeof a, tag);
	mic = zbi_get32(tag);

	CHECK(gpCcmStar(GP_APP_ID_SRC_ID, id, 0, GP_SEC_LEVEL_4BFC_4BMIC, 0, 0x0a, sizeof payload,
			payload, FALSE, FALSE, mic, key) == SUCCESS);
	CHECK(payload[0] == 0x22 && payload[1] == 0x55);
	CHECK(gpCcmStar(GP_APP_ID_SRC_ID, id, 0, GP_SEC_LEVEL_4BFC_4BMIC, 0, 0x0a, sizeof payload,
			payload, FALSE, FALSE, mic ^ 1, key) == FAILURE);
	return t_failed != 0;
}

/* The header builder is open SDK code: the two octets of a data frame with
 * extension (gp.md 3). */
gp_nwkHdrFrameCtrl_t gpNwkHdrFrameCtrlBuild(u8 frameType, bool autoComm, u8 appId, u8 secLevel,
					    u8 secKey, bool rxAfterTx, bool direction,
					    gp_extNwkFrameCtrl_t *ext)
{
	gp_nwkHdrFrameCtrl_t fc;
	u8 v = 0x8c;
	u8 e = (u8)(appId | (secLevel << 3) | (secKey << 5) | (rxAfterTx << 6) | (direction << 7));

	(void)frameType;
	(void)autoComm;
	memcpy(&fc, &v, 1);
	memcpy(ext, &e, 1);
	return fc;
}
