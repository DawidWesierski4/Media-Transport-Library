/* SPDX-License-Identifier: BSD-3-Clause
 * Copyright(c) 2026 Intel Corporation
 *
 * ST40 RX in ST40_RX_FLAG_FAST_METADATA mode: SMPTE ST 2110-41 packets reach
 * the app untouched. Payload bits that would read as RFC 8331 F bits must not
 * drop packets, drive interlace detection or count cross-port mismatches.
 *
 * Build: meson setup build_unit -Denable_unit_tests=true && ninja -C build_unit
 * Run:   ./build_unit/tests/unit/UnitTest --gtest_filter='St40RxFmdTest.*'
 */

#include <arpa/inet.h>
#include <gtest/gtest.h>

#include <cstring>
#include <vector>

#include "session/st40/st40_rx_test_base.h"
#include "st40_api.h"

namespace {
constexpr uint32_t kDit = 0x123456;
constexpr uint32_t kTs = 1000;

/* An FMD data item whose first word reads as an RFC 8331 header with `f_bits`. */
std::vector<uint8_t> rfc8331_lookalike_item(uint8_t f_bits) {
  struct st40_rfc8331_payload_hdr_common hdr;
  memset(&hdr, 0, sizeof(hdr));
  hdr.first_hdr_chunk.anc_count = 1;
  hdr.first_hdr_chunk.f = f_bits;
  uint32_t word = htonl(hdr.swapped_handle);

  std::vector<uint8_t> item(8, 0xc3);
  memcpy(item.data(), &word, sizeof(word));
  return item;
}

std::vector<uint8_t> fmd_packet(uint16_t seq, uint32_t ts,
                                const std::vector<uint8_t>& item) {
  struct st40_fmd_rtp_hdr hdr;
  memset(&hdr, 0, sizeof(hdr));
  hdr.base.version = 2;
  hdr.base.marker = 1;
  hdr.base.seq_number = htons(seq);
  hdr.base.tmstamp = htonl(ts);
  hdr.fmd_hdr_chunk.data_item_type = kDit;
  hdr.fmd_hdr_chunk.data_item_k_bit = 0;
  hdr.fmd_hdr_chunk.data_item_length = item.size() / 4;
  hdr.swapped_fmd_hdr_chunk = htonl(hdr.swapped_fmd_hdr_chunk);

  std::vector<uint8_t> pkt(sizeof(hdr) + item.size());
  memcpy(pkt.data(), &hdr, sizeof(hdr));
  memcpy(pkt.data() + sizeof(hdr), item.data(), item.size());
  return pkt;
}
}  // namespace

class St40RxFmdTest : public St40RxBaseTest {
 protected:
  void SetUp() override {
    St40RxBaseTest::SetUp();
    ut40_ctx_set_fmd(ctx_);
  }

  int feed_fmd(uint16_t seq, uint32_t ts, const std::vector<uint8_t>& item,
               enum mtl_session_port port) {
    auto pkt = fmd_packet(seq, ts, item);
    return ut40_feed_rtp_bytes(ctx_, pkt.data(), static_cast<uint16_t>(pkt.size()), port);
  }
};

TEST_F(St40RxFmdTest, PayloadLookingLikeInvalidFBitsIsAccepted) {
  EXPECT_EQ(feed_fmd(0, kTs, rfc8331_lookalike_item(0x1), MTL_SESSION_PORT_P), 0);

  EXPECT_EQ(wrong_interlace(), 0u);
  EXPECT_EQ(received(), 1u);
}

TEST_F(St40RxFmdTest, EnqueuedPacketIsByteIdentical) {
  ut40_drain_paused guard;
  auto sent = fmd_packet(0, kTs, rfc8331_lookalike_item(0x2));
  ASSERT_EQ(ut40_feed_rtp_bytes(ctx_, sent.data(), static_cast<uint16_t>(sent.size()),
                                MTL_SESSION_PORT_P),
            0);

  std::vector<uint8_t> got(sent.size() + 16);
  int len = ut40_ring_dequeue_rtp(got.data(), static_cast<uint16_t>(got.size()));

  ASSERT_EQ(len, static_cast<int>(sent.size()));
  EXPECT_EQ(memcmp(got.data(), sent.data(), sent.size()), 0);
}

TEST_F(St40RxFmdTest, PayloadFBitsDoNotDriveInterlace) {
  ut40_ctx_set_interlace_auto(ctx_, true);

  ASSERT_EQ(feed_fmd(0, kTs, rfc8331_lookalike_item(0x2), MTL_SESSION_PORT_P), 0);
  ASSERT_EQ(feed_fmd(1, kTs + 1, rfc8331_lookalike_item(0x3), MTL_SESSION_PORT_P), 0);

  EXPECT_EQ(interlace_first(), 0u);
  EXPECT_EQ(interlace_second(), 0u);
  EXPECT_FALSE(ut40_ctx_interlaced(ctx_));
}

TEST_F(St40RxFmdTest, PayloadFBitsDoNotCountCrossPortMismatch) {
  feed_fmd(0, kTs, rfc8331_lookalike_item(0x2), MTL_SESSION_PORT_P);
  feed_fmd(0, kTs, rfc8331_lookalike_item(0x3), MTL_SESSION_PORT_R);

  EXPECT_EQ(field_bit_mismatch(), 0u);
}

TEST_F(St40RxFmdTest, DuplicateOnRedundantPortIsFiltered) {
  auto item = rfc8331_lookalike_item(0x0);

  EXPECT_EQ(feed_fmd(0, kTs, item, MTL_SESSION_PORT_P), 0);
  EXPECT_EQ(feed_fmd(0, kTs, item, MTL_SESSION_PORT_R), -EAGAIN);

  EXPECT_EQ(redundant(), 1u);
  EXPECT_EQ(received(), 1u);
  EXPECT_EQ(unrecovered(), 0u);
}

TEST_F(St40RxFmdTest, OpsCheckAcceptsRtpLevel) {
  EXPECT_EQ(ut40_ops_check(ST40_TYPE_RTP_LEVEL, ST40_RX_FLAG_FAST_METADATA), 0);
}

TEST_F(St40RxFmdTest, OpsCheckRejectsFrameLevel) {
  ASSERT_EQ(ut40_ops_check(ST40_TYPE_FRAME_LEVEL, 0), 0);

  EXPECT_EQ(ut40_ops_check(ST40_TYPE_FRAME_LEVEL, ST40_RX_FLAG_FAST_METADATA), -EINVAL);
}
