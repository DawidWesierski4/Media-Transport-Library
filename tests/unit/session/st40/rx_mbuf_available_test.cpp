/* SPDX-License-Identifier: BSD-3-Clause
 * Copyright(c) 2026 Intel Corporation
 *
 * ST40 RX USDT rx_mbuf_available: its data_size argument is the ST40 payload, with no
 * Ethernet/IP/UDP header, no Ethernet padding and no RFC 8331 or fast metadata header.
 *
 * Build: meson setup build_unit -Denable_unit_tests=true && ninja -C build_unit
 * Run:   ./build_unit/tests/unit/UnitTest --gtest_filter='St40RxMbufAvailable*'
 */

#include <gtest/gtest.h>

#include <vector>

#include "session/st40/st40_rx_test_base.h"

namespace {
constexpr uint32_t kDit = 0x123456;

void append_be32(std::vector<uint8_t>& pkt, uint32_t v) {
  for (int shift = 24; shift >= 0; shift -= 8)
    pkt.push_back(static_cast<uint8_t>(v >> shift));
}

/* seq 0, timestamp 1000, ssrc 0 */
std::vector<uint8_t> rtp_header() {
  return {0x80, 0, 0, 0, 0, 0, 0x03, 0xe8, 0, 0, 0, 0};
}

std::vector<uint8_t> rfc8331_packet(uint16_t payload_len) {
  auto pkt = rtp_header();
  append_be32(pkt, payload_len); /* extended sequence number 0, length */
  append_be32(pkt, 1u << 24);    /* ANC_Count 1 */
  pkt.resize(pkt.size() + payload_len, 0xa5);
  return pkt;
}

/* One data item of `contents_len` bytes zero-padded to a word, or none if 0. */
std::vector<uint8_t> fmd_packet(uint16_t contents_len) {
  uint32_t words = (contents_len + 3) / 4;
  auto pkt = rtp_header();
  if (!contents_len) return pkt;
  append_be32(pkt, (kDit << 10) | words);
  pkt.resize(pkt.size() + words * 4, 0xc3);
  return pkt;
}
}  // namespace

class St40RxMbufAvailableTest : public St40RxBaseTest {
 protected:
  void SetUp() override {
    St40RxBaseTest::SetUp();
    ut40_usdt_rx_mbuf_available_reset();
  }

  uint32_t data_size(const std::vector<uint8_t>& pkt, uint16_t eth_pad = 0) {
    EXPECT_EQ(
        ut40_feed_rtp_bytes_padded(ctx_, pkt.data(), static_cast<uint16_t>(pkt.size()),
                                   eth_pad, MTL_SESSION_PORT_P),
        0);
    return ut40_usdt_rx_mbuf_available_data_size();
  }
};

TEST_F(St40RxMbufAvailableTest, Rfc8331DataSizeIsThePayloadPastItsHeader) {
  EXPECT_EQ(data_size(rfc8331_packet(8), 4), 8u);
}

class St40RxMbufAvailableFmdTest : public St40RxMbufAvailableTest {
 protected:
  void SetUp() override {
    St40RxMbufAvailableTest::SetUp();
    ut40_ctx_set_fmd(ctx_);
  }
};

TEST_F(St40RxMbufAvailableFmdTest, DataSizeIsTheItemContents) {
  EXPECT_EQ(data_size(fmd_packet(1024)), 1024u);
}

TEST_F(St40RxMbufAvailableFmdTest, DataSizeOfAThreeByteItemIsItsPaddedWord) {
  EXPECT_EQ(data_size(fmd_packet(3)), 4u);
}

/* 54-byte frame, padded to 60 on the wire. */
TEST_F(St40RxMbufAvailableFmdTest, DataSizeOfAZeroItemPacketIsZero) {
  EXPECT_EQ(data_size(fmd_packet(0), 6), 0u);
}
