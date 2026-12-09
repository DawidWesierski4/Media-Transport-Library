/* SPDX-License-Identifier: BSD-3-Clause
 * Copyright(c) 2026 Intel Corporation
 *
 * C harness API for the MTL_FLAG_PTP_SHM page reader: the static reader functions of
 * mt_ptp_shm.c, and a fake PCI device tree for mt_ptp_shm_open().
 */

#ifndef TESTS_UNIT_PTP_PTP_SHM_HARNESS_H
#define TESTS_UNIT_PTP_PTP_SHM_HARNESS_H

#include <stddef.h>
#include <stdint.h>

#include "mt_ptp_shm.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A valid page: ptp_ns at guest_tsc, and a TSC of rte_get_tsc_hz(). */
void ut_ptp_shm_page_init(struct mt_ptp_shm_page* pg, uint64_t guest_tsc,
                          uint64_t ptp_ns);
uint64_t ut_ptp_shm_tsc(void);

uint64_t ut_ptp_shm_extrapolate(const struct mt_ptp_shm_page* sample, uint64_t now_tsc);
/* A reader of a page that the test owns; NULL if the page is not valid. */
struct mt_ptp_shm_ctx* ut_ptp_shm_open_page(struct mt_ptp_shm_page* pg);
uint64_t ut_ptp_shm_now_tsc(struct mt_ptp_shm_ctx* ctx, uint64_t now_tsc);

/* An empty PCI device tree for mt_ptp_shm_open(); 0 or a negative errno. */
int ut_ptp_shm_tree_create(void);
void ut_ptp_shm_tree_destroy(void);
/* A device of the tree with pg in a resource2 file of 4096 bytes; pg NULL gives none. */
int ut_ptp_shm_tree_add(const char* bdf, uint16_t vendor, uint16_t device,
                        const struct mt_ptp_shm_page* pg);

#ifdef __cplusplus
}
#endif

#endif
