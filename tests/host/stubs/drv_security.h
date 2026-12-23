/* SPDX-License-Identifier: Apache-2.0 */
/* Host test only: the line of src/sdk/proj/drivers/drv_security.h that
 * ss_ccm.c calls. run.sh checks that it is verbatim there. */
#ifndef DRV_SECURITY_STUB_H
#define DRV_SECURITY_STUB_H

#include "tl_common.h"

void drv_aes_encrypt(u8 *key, u8 *plain, u8 *result);

#endif /* DRV_SECURITY_STUB_H */
