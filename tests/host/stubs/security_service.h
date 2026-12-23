/* SPDX-License-Identifier: Apache-2.0 */
/* Host test only: the prototypes of src/sdk/zigbee/ss/security_service.h
 * that ss_ccm.c defines. run.sh checks that each line is verbatim there. */
#ifndef SECURITY_SERVICE_STUB_H
#define SECURITY_SERVICE_STUB_H

#include "tl_common.h"

void ss_mmoHash(u8 *data, u8 len, u8 *result);
u8 aes_ccmAuthTran(u8 M, u8 *key, u8 *iv, u8 *mStr, u16 mStrLen, u8 *aStr, u8 aStrLen, u8 *result);
u8 aes_ccmEncTran(u8 M, u8 *key, u8 *iv, u8 *mStr, u16 mStrLen, u8 *aStr, u8 aStrLen, u8 *result);
u8 aes_ccmDecTran(u8 micLen, u8 *key, u8 *iv, u8 *mStr, u16 mStrLen, u8 *aStr, u8 aStrLen, u8 *mic);
u8 aes_ccmDecAuthTran(u8 micLen, u8 *key, u8 *iv, u8 *mStr, u16 mStrLen, u8 *aStr, u8 aStrLen, u8 *mic);

#endif /* SECURITY_SERVICE_STUB_H */
