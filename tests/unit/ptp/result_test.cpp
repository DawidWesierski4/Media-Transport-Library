/* SPDX-License-Identifier: BSD-3-Clause
 * Copyright(c) 2026 Intel Corporation
 */

#include <gtest/gtest.h>

#include "ptp/ptp_harness.h"

class PtpResultTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_EQ(ut_ptp_init(), 0);
    ctx_ = ut_ptp_create();
    ASSERT_NE(ctx_, nullptr);
  }
  void TearDown() override {
    ut_ptp_destroy(ctx_);
  }
  ut_ptp_ctx* ctx_ = nullptr;
};

TEST_F(PtpResultTest, ResetClearsBothExpectedPathDeltas) {
  ut_ptp_set_expect_t2_t1_delta_avg(ctx_, 400);
  ut_ptp_set_expect_t4_t3_delta_avg(ctx_, 500);
  ut_ptp_result_reset(ctx_);
  EXPECT_EQ(ut_ptp_expect_t2_t1_delta_avg(ctx_), 0);
  EXPECT_EQ(ut_ptp_expect_t4_t3_delta_avg(ctx_), 0);
}
