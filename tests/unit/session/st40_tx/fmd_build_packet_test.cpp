/* SPDX-License-Identifier: BSD-3-Clause
 * Copyright(c) 2026 Intel Corporation
 *
 * ST40 TX in ST40_TX_FLAG_FAST_METADATA mode: SMPTE ST 2110-41 packet layout,
 * default payload type, mbuf capacity checks, oversized data item abort and
 * ops validation. The RFC 8331 path is pinned alongside as a regression guard.
 *
 * Build: meson setup build_unit -Denable_unit_tests=true && ninja -C build_unit
 * Run:   ./build_unit/tests/unit/UnitTest --gtest_filter='St40TxFmd*'
 */

#include <arpa/inet.h>
#include <gtest/gtest.h>

#include <cstring>
#include <vector>

#include "session/st40_tx_harness.h"
#include "st40_api.h"

namespace {
constexpr uint32_t kDit = 0x2a5a5a;
constexpr uint8_t kKBit = 1;
constexpr size_t kRtpBaseLen = 12;
constexpr size_t kFmdRtpLen = 16;
constexpr size_t kRfc8331RtpLen = 20;
constexpr uint8_t kFmdDefaultPt = 115;
constexpr uint8_t kAncDefaultPt = 113;
constexpr uint32_t kMaxDataItem = 1436; /* ST_PKT_MAX_ETHER_BYTES - 58-byte FMD header */

uint32_t padded(uint32_t n) {
  return (n + 3) / 4 * 4;
}

uint32_t fmd_word(uint32_t dit, uint8_t k, uint32_t words) {
  return (dit << 10) | (static_cast<uint32_t>(k) << 9) | words;
}

uint32_t be32_at(const uint8_t* p) {
  uint32_t v;
  memcpy(&v, p, sizeof(v));
  return ntohl(v);
}

uint16_t be16_at(const uint8_t* p) {
  uint16_t v;
  memcpy(&v, p, sizeof(v));
  return ntohs(v);
}

std::vector<uint8_t> pattern(uint32_t n) {
  std::vector<uint8_t> v(n);
  for (uint32_t i = 0; i < n; i++) v[i] = static_cast<uint8_t>(0xa0 + i);
  return v;
}
}  // namespace

class St40TxFmdTest : public ::testing::Test {
 protected:
  ut_txa_ctx* ctx_ = nullptr;
  std::vector<struct rte_mbuf*> mbufs_;

  void SetUp() override {
    ASSERT_EQ(ut_txa_init(), 0);
    ctx_ = ut_txa_create();
    ASSERT_NE(ctx_, nullptr);
  }

  void TearDown() override {
    for (auto* m : mbufs_) ut_txa_free_mbuf(m);
    ut_txa_destroy(ctx_);
  }

  /* junk-filled: a byte the builder skips must not read back as pre-zeroed memory */
  struct rte_mbuf* mbuf(size_t room) {
    struct rte_mbuf* m = ut_txa_alloc_mbuf(room);
    if (!m) return nullptr;
    mbufs_.push_back(m);
    memset(ut_txa_pkt_data(m), 0xa5, room);
    return m;
  }

  /* One FMD frame through the frame tasklet, scheduled an epoch ahead so the first step
   * only syncs pacing and the second builds. */
  void prepare_fmd_frame(uint8_t* data, uint32_t size, unsigned int packets = 1) {
    ut_txa_set_cur_epochs(ctx_, 10);
    ut_txa_set_mock_ptp_time(ctx_, 10 * 1000 * 1000);
    ut_txa_set_mock_tsc_time(ctx_, 0);
    ASSERT_EQ(ut_txa_prepare_frame_tasklet(ctx_, ST10_TIMESTAMP_FMT_TAI, 0, packets), 0);
    ut_txa_set_fmd(ctx_, kDit, kKBit);
    ut_txa_set_frame_payload(ctx_, data, size);
  }

  void step_frame() {
    ut_txa_step_frame_tasklet(ctx_);
    ut_txa_set_mock_tsc_time(ctx_, ut_txa_tsc_time_cursor(ctx_));
    ut_txa_step_frame_tasklet(ctx_);
  }

  /* RTP header of a packet from either builder; the no-chain one carries eth/ipv4/udp. */
  const uint8_t* build(bool with_udp_hdr, uint32_t* rtp_len) {
    struct rte_mbuf* m = mbuf(2048);
    if (!m) return nullptr;
    int ret =
        with_udp_hdr ? ut_txa_build_packet(ctx_, m) : ut_txa_build_rtp_packet(ctx_, m);
    if (ret < 0) return nullptr;
    size_t off = with_udp_hdr ? ut_txa_udp_hdr_len() : 0;
    *rtp_len = ut_txa_pkt_data_len(m) - off;
    return ut_txa_pkt_data(m) + off;
  }
};

class St40TxFmdBuildTest : public St40TxFmdTest,
                           public ::testing::WithParamInterface<bool> {};

/* Header is base RTP + one FMD word; payload is the data item zero-padded to a word. */
TEST_P(St40TxFmdBuildTest, DataItemFollowsFmdWordPaddedToWord) {
  for (uint32_t n : {48u, 13u}) {
    auto data = pattern(n);
    ut_txa_set_fmd(ctx_, kDit, kKBit);
    ut_txa_set_frame_payload(ctx_, data.data(), n);

    uint32_t rtp_len = 0;
    const uint8_t* rtp = build(GetParam(), &rtp_len);
    ASSERT_NE(rtp, nullptr) << "n=" << n;

    EXPECT_EQ(rtp_len, kFmdRtpLen + padded(n)) << "n=" << n;
    uint32_t word = be32_at(rtp + kRtpBaseLen);
    EXPECT_EQ(word >> 10, kDit) << "n=" << n;
    EXPECT_EQ((word >> 9) & 0x1, kKBit) << "n=" << n;
    EXPECT_EQ(word & 0x1ff, padded(n) / 4) << "n=" << n;
    EXPECT_EQ(memcmp(rtp + kFmdRtpLen, data.data(), n), 0) << "n=" << n;
    for (uint32_t i = n; i < padded(n); i++)
      EXPECT_EQ(rtp[kFmdRtpLen + i], 0) << "pad byte " << i << " n=" << n;
  }
}

/* The no-chain packet is the 58-byte FMD header plus the padded data item. */
TEST_F(St40TxFmdTest, FullPacketIsFmdHeaderPlusPaddedItem) {
  auto data = pattern(13);
  ut_txa_set_fmd(ctx_, kDit, kKBit);
  ut_txa_set_frame_payload(ctx_, data.data(), 13);
  struct rte_mbuf* m = mbuf(2048);
  ASSERT_NE(m, nullptr);

  ASSERT_GE(ut_txa_build_packet(ctx_, m), 0);

  EXPECT_EQ(ut_txa_fmd_hdr_len(), 58u);
  EXPECT_EQ(ut_txa_pkt_pkt_len(m), 58u + padded(13));
}

/* An empty data item is one header-only packet with length 0. */
TEST_P(St40TxFmdBuildTest, EmptyDataItemSendsHeaderOnly) {
  ut_txa_set_fmd(ctx_, kDit, kKBit);
  ut_txa_set_frame_payload(ctx_, nullptr, 0);

  uint32_t rtp_len = 0;
  const uint8_t* rtp = build(GetParam(), &rtp_len);
  ASSERT_NE(rtp, nullptr);

  EXPECT_EQ(rtp_len, kFmdRtpLen);
  EXPECT_EQ(be32_at(rtp + kRtpBaseLen), fmd_word(kDit, kKBit, 0));
}

/* No extended seq: bytes 12..15 stay the FMD word and seq wraps in the base header. */
TEST_P(St40TxFmdBuildTest, SeqWrapsInBaseHeaderOnly) {
  auto data = pattern(8);
  ut_txa_set_fmd(ctx_, kDit, kKBit);
  ut_txa_set_frame_payload(ctx_, data.data(), 8);
  ut_txa_set_seq(ctx_, 0xffff);

  for (uint16_t expected_seq : {0xffff, 0x0000}) {
    uint32_t rtp_len = 0;
    const uint8_t* rtp = build(GetParam(), &rtp_len);
    ASSERT_NE(rtp, nullptr);
    EXPECT_EQ(be16_at(rtp + 2), expected_seq);
    EXPECT_EQ(be32_at(rtp + kRtpBaseLen), fmd_word(kDit, kKBit, 2))
        << "seq " << expected_seq;
  }
}

/* A frame is one packet, so every FMD packet ends its frame. */
TEST_P(St40TxFmdBuildTest, SinglePacketFrameCarriesMarker) {
  auto data = pattern(8);
  ut_txa_set_fmd(ctx_, kDit, kKBit);
  ut_txa_set_frame_payload(ctx_, data.data(), 8);

  uint32_t rtp_len = 0;
  const uint8_t* rtp = build(GetParam(), &rtp_len);
  ASSERT_NE(rtp, nullptr);

  EXPECT_TRUE(rtp[1] & 0x80);
}

INSTANTIATE_TEST_SUITE_P(Builders, St40TxFmdBuildTest, ::testing::Bool(),
                         [](const ::testing::TestParamInfo<bool>& info) {
                           return info.param ? "NoChain" : "Chain";
                         });

/* The public header struct maps onto the network-order FMD word. */
TEST_F(St40TxFmdTest, RtpHdrStructMatchesWireLayout) {
  struct st40_fmd_rtp_hdr hdr;
  memset(&hdr, 0, sizeof(hdr));
  hdr.fmd_hdr_chunk.data_item_type = kDit;
  hdr.fmd_hdr_chunk.data_item_k_bit = kKBit;
  hdr.fmd_hdr_chunk.data_item_length = 5;
  hdr.swapped_fmd_hdr_chunk = htonl(hdr.swapped_fmd_hdr_chunk);

  EXPECT_EQ(sizeof(hdr), kFmdRtpLen);
  EXPECT_EQ(be32_at(reinterpret_cast<const uint8_t*>(&hdr) + kRtpBaseLen),
            fmd_word(kDit, kKBit, 5));
}

class St40TxFmdPayloadTypeTest : public St40TxFmdTest {
 protected:
  uint8_t built_pt() {
    uint32_t rtp_len = 0;
    const uint8_t* rtp = build(true, &rtp_len);
    return rtp ? (rtp[1] & 0x7f) : 0;
  }
};

TEST_F(St40TxFmdPayloadTypeTest, FmdDefaultsTo115) {
  ut_txa_set_fmd(ctx_, kDit, kKBit);
  ut_txa_set_frame_payload(ctx_, nullptr, 0);
  ASSERT_EQ(ut_txa_init_hdr(ctx_, 0), 0);

  EXPECT_EQ(built_pt(), kFmdDefaultPt);
}

TEST_F(St40TxFmdPayloadTypeTest, AncStaysAt113) {
  ut_txa_set_frame_payload(ctx_, nullptr, 0);
  ASSERT_EQ(ut_txa_init_hdr(ctx_, 0), 0);

  EXPECT_EQ(built_pt(), kAncDefaultPt);
}

TEST_F(St40TxFmdPayloadTypeTest, FmdHonoursExplicitPayloadType) {
  ut_txa_set_fmd(ctx_, kDit, kKBit);
  ut_txa_set_frame_payload(ctx_, nullptr, 0);
  ASSERT_EQ(ut_txa_init_hdr(ctx_, 100), 0);

  EXPECT_EQ(built_pt(), 100);
}

/* FMD sends data/data_size as is; ANC meta set on the frame does not leak in. */
TEST_F(St40TxFmdTest, AncMetaIsIgnored) {
  auto data = pattern(13);
  ut_txa_set_fmd(ctx_, kDit, kKBit);
  ut_txa_set_frame_payload(ctx_, data.data(), 13);
  ut_txa_set_anc_meta(ctx_, 8, 1);

  uint32_t rtp_len = 0;
  const uint8_t* rtp = build(true, &rtp_len);
  ASSERT_NE(rtp, nullptr);

  EXPECT_EQ(rtp_len, kFmdRtpLen + padded(13));
  EXPECT_EQ(memcmp(rtp + kFmdRtpLen, data.data(), 13), 0);
}

/* The RFC 8331 path still writes ext seq and the payload length field. */
TEST_F(St40TxFmdTest, Rfc8331KeepsExtSeqAndLength) {
  auto udw = pattern(8);
  ut_txa_set_frame_payload(ctx_, udw.data(), 8);
  ut_txa_set_anc_meta(ctx_, 8, 1);
  ut_txa_set_seq(ctx_, 0xffff);

  uint32_t first_len = 0, second_len = 0;
  const uint8_t* first = build(true, &first_len);
  const uint8_t* second = build(true, &second_len);
  ASSERT_NE(first, nullptr);
  ASSERT_NE(second, nullptr);

  EXPECT_EQ(be16_at(first + 2), 0xffff);
  EXPECT_EQ(be16_at(first + 12), 0x0000) << "ext seq before wrap";
  EXPECT_EQ(be16_at(second + 2), 0x0000);
  EXPECT_EQ(be16_at(second + 12), 0x0001) << "ext seq after wrap";
  EXPECT_EQ(second_len, kRfc8331RtpLen + st40_rfc8331_payload_bytes(8));
  EXPECT_EQ(be16_at(second + 14), st40_rfc8331_payload_bytes(8)) << "length";
}

/* kPayloadLen is a word multiple, so the padded write equals the granted room. */
class St40TxFmdCapacityTest : public St40TxFmdTest {
 protected:
  static constexpr uint32_t kPayloadLen = 48;
  uint8_t payload_[kPayloadLen] = {};

  void SetUp() override {
    St40TxFmdTest::SetUp();
    ut_txa_set_fmd(ctx_, kDit, kKBit);
    ut_txa_set_frame_payload(ctx_, payload_, kPayloadLen);
  }
};

TEST_F(St40TxFmdCapacityTest, RejectsBufferTooSmallForHeader) {
  struct rte_mbuf* m = mbuf(ut_txa_fmd_hdr_len() - 1);
  ASSERT_NE(m, nullptr);

  EXPECT_LT(ut_txa_build_packet(ctx_, m), 0);

  EXPECT_EQ(ut_txa_pkt_data_len(m), 0u);
  EXPECT_EQ(ut_txa_pkt_pkt_len(m), 0u);
}

TEST_F(St40TxFmdCapacityTest, BuildsPacketThatExactlyFits) {
  size_t room = ut_txa_fmd_hdr_len() + kPayloadLen;
  struct rte_mbuf* m = mbuf(room);
  ASSERT_NE(m, nullptr);

  EXPECT_GE(ut_txa_build_packet(ctx_, m), 0);

  EXPECT_EQ(ut_txa_pkt_data_len(m), room);
  EXPECT_EQ(ut_txa_pkt_pkt_len(m), room);
}

TEST_F(St40TxFmdCapacityTest, RejectsBufferOneByteShortOfPayload) {
  struct rte_mbuf* m = mbuf(ut_txa_fmd_hdr_len() + kPayloadLen - 1);
  ASSERT_NE(m, nullptr);

  EXPECT_LT(ut_txa_build_packet(ctx_, m), 0);

  EXPECT_EQ(ut_txa_pkt_pkt_len(m), 0u);
}

TEST_F(St40TxFmdCapacityTest, ChainRejectsBufferOneByteShortOfPayload) {
  struct rte_mbuf* m = mbuf(kFmdRtpLen + kPayloadLen - 1);
  ASSERT_NE(m, nullptr);

  EXPECT_LT(ut_txa_build_rtp_packet(ctx_, m), 0);

  EXPECT_EQ(ut_txa_pkt_pkt_len(m), 0u);
}

/* The largest data item exactly fills the chain payload mbuf. */
TEST_F(St40TxFmdTest, MaxDataItemFitsChainRoom) {
  std::vector<uint8_t> data(kMaxDataItem, 0x5a);
  ut_txa_set_fmd(ctx_, kDit, kKBit);
  ut_txa_set_frame_payload(ctx_, data.data(), kMaxDataItem);
  struct rte_mbuf* m = mbuf(ut_txa_chain_room());
  ASSERT_NE(m, nullptr);

  EXPECT_EQ(ut_txa_build_rtp_packet(ctx_, m), 0);

  EXPECT_EQ(ut_txa_pkt_data_len(m), ut_txa_chain_room());
}

/* One byte past the largest data item aborts the frame and hands the buffer back. */
TEST_F(St40TxFmdTest, OversizedDataItemAbortsFrame) {
  std::vector<uint8_t> data(kMaxDataItem + 1, 0x5a);
  prepare_fmd_frame(data.data(), static_cast<uint32_t>(data.size()));

  step_frame();

  EXPECT_EQ(ut_txa_notify_frame_done_calls(ctx_), 1);
  EXPECT_EQ(ut_txa_stat_build_ret_code(ctx_), ut_txa_err_anc_too_large());
  EXPECT_TRUE(ut_txa_session_waiting_frame(ctx_));
  EXPECT_EQ(ut_txa_queued_packets(ctx_), 0u);
}

/* Stale ANC meta[] under split mode, as the debug test patterns force, would be one
 * packet per meta entry; the FMD frame is still one packet. */
TEST_F(St40TxFmdTest, TaskletSendsOnePacketDespiteStaleAncMeta) {
  auto data = pattern(13);
  prepare_fmd_frame(data.data(), 13, 2);
  ut_txa_set_anc_meta(ctx_, 255, ST40_MAX_META);

  step_frame();

  EXPECT_EQ(ut_txa_queued_packets(ctx_), 1u);
  EXPECT_EQ(ut_txa_notify_frame_done_calls(ctx_), 1);
  EXPECT_EQ(ut_txa_stat_port_frames(ctx_), 1u);
  EXPECT_TRUE(ut_txa_session_waiting_frame(ctx_));
}

/* An app-built FMD packet whose first data word reads as RFC 8331 F=0b11. */
std::vector<uint8_t> app_fmd_packet() {
  struct st40_fmd_rtp_hdr hdr;
  memset(&hdr, 0, sizeof(hdr));
  hdr.base.version = 2;
  hdr.base.marker = 1;
  hdr.base.tmstamp = htonl(1234);
  hdr.fmd_hdr_chunk.data_item_type = kDit;
  hdr.fmd_hdr_chunk.data_item_k_bit = kKBit;
  hdr.fmd_hdr_chunk.data_item_length = 2;
  hdr.swapped_fmd_hdr_chunk = htonl(hdr.swapped_fmd_hdr_chunk);

  std::vector<uint8_t> pkt(sizeof(hdr) + 8, 0x3c);
  memcpy(pkt.data(), &hdr, sizeof(hdr));
  pkt[kFmdRtpLen] = 0x01;
  pkt[kFmdRtpLen + 1] = 0xc0;
  return pkt;
}

/* An app-built RFC 8331 header, first chunk in host order as the lib expects it. */
std::vector<uint8_t> app_rfc8331_packet(uint8_t f_bits) {
  struct st40_rfc8331_rtp_hdr hdr;
  memset(&hdr, 0, sizeof(hdr));
  hdr.base.version = 2;
  hdr.base.marker = 1;
  hdr.base.tmstamp = htonl(1234);
  hdr.first_hdr_chunk.anc_count = 1;
  hdr.first_hdr_chunk.f = f_bits;

  std::vector<uint8_t> pkt(sizeof(hdr));
  memcpy(pkt.data(), &hdr, sizeof(hdr));
  return pkt;
}

uint32_t host_word_at(const uint8_t* p) {
  uint32_t v;
  memcpy(&v, p, sizeof(v));
  return v;
}

/* Everything but the RTP timestamp (bytes 4..7), which the lib re-paces. */
void expect_same_but_tmstamp(const uint8_t* got, const std::vector<uint8_t>& sent) {
  EXPECT_EQ(memcmp(got, sent.data(), 4), 0);
  EXPECT_EQ(memcmp(got + 8, sent.data() + 8, sent.size() - 8), 0);
}

class St40TxRtpLevelTest : public St40TxFmdTest {
 protected:
  /* RTP bytes of `sent` after the no-chain update, behind eth/ipv4/udp. */
  const uint8_t* update_no_chain(const std::vector<uint8_t>& sent) {
    size_t off = ut_txa_udp_hdr_len();
    struct rte_mbuf* m = mbuf(2048);
    if (!m) return nullptr;
    memcpy(ut_txa_pkt_data(m) + off, sent.data(), sent.size());
    ut_txa_set_pkt_len(m, off + sent.size());
    if (ut_txa_rtp_update_packet(ctx_, m) < 0) return nullptr;
    return ut_txa_pkt_data(m) + off;
  }

  /* RTP bytes of `sent` after being chained behind a header mbuf. */
  const uint8_t* update_chain(const std::vector<uint8_t>& sent) {
    struct rte_mbuf* hdr = mbuf(2048);
    struct rte_mbuf* rtp = ut_txa_alloc_mbuf(2048);
    if (!hdr || !rtp) {
      if (rtp) ut_txa_free_mbuf(rtp);
      return nullptr;
    }
    memcpy(ut_txa_pkt_data(rtp), sent.data(), sent.size());
    ut_txa_set_pkt_len(rtp, sent.size());
    ut_txa_build_packet_chain(ctx_, hdr, rtp);
    return ut_txa_pkt_data(rtp);
  }
};

TEST_F(St40TxRtpLevelTest, FmdNoChainLeavesPacketUntouched) {
  ut_txa_set_fmd(ctx_, kDit, kKBit);
  ut_txa_set_rtp_level(ctx_, true);
  auto sent = app_fmd_packet();

  const uint8_t* got = update_no_chain(sent);
  ASSERT_NE(got, nullptr);

  expect_same_but_tmstamp(got, sent);
  EXPECT_EQ(ut_txa_stat_interlace_first(ctx_), 0u);
  EXPECT_EQ(ut_txa_stat_interlace_second(ctx_), 0u);
}

TEST_F(St40TxRtpLevelTest, FmdChainLeavesPacketUntouched) {
  ut_txa_set_fmd(ctx_, kDit, kKBit);
  ut_txa_set_rtp_level(ctx_, true);
  auto sent = app_fmd_packet();

  const uint8_t* got = update_chain(sent);
  ASSERT_NE(got, nullptr);

  expect_same_but_tmstamp(got, sent);
  EXPECT_EQ(ut_txa_stat_interlace_first(ctx_), 0u);
  EXPECT_EQ(ut_txa_stat_interlace_second(ctx_), 0u);
}

TEST_F(St40TxRtpLevelTest, Rfc8331NoChainSwapsChunkAndCountsField) {
  ut_txa_set_rtp_level(ctx_, true);
  auto sent = app_rfc8331_packet(0x3);

  const uint8_t* got = update_no_chain(sent);
  ASSERT_NE(got, nullptr);

  EXPECT_EQ(be32_at(got + 16), host_word_at(sent.data() + 16));
  EXPECT_EQ(ut_txa_stat_interlace_second(ctx_), 1u);
}

TEST_F(St40TxRtpLevelTest, Rfc8331ChainSwapsChunk) {
  /* progressive: only the unconditional chunk swap is under test */
  ut_txa_set_rtp_level(ctx_, false);
  auto sent = app_rfc8331_packet(0x0);

  const uint8_t* got = update_chain(sent);
  ASSERT_NE(got, nullptr);

  EXPECT_EQ(be32_at(got + 16), host_word_at(sent.data() + 16));
}

TEST_F(St40TxFmdTest, OpsCheckAcceptsValidFmd) {
  EXPECT_EQ(ut_txa_ops_check(ST40_TX_FLAG_FAST_METADATA, 0x3fffff, 1), 0);
}

TEST_F(St40TxFmdTest, OpsCheckRejectsFmdWithSplitAnc) {
  EXPECT_EQ(
      ut_txa_ops_check(ST40_TX_FLAG_FAST_METADATA | ST40_TX_FLAG_SPLIT_ANC_BY_PKT, 0, 0),
      -EINVAL);
}

TEST_F(St40TxFmdTest, OpsCheckRejectsDitWiderThan22Bits) {
  EXPECT_EQ(ut_txa_ops_check(ST40_TX_FLAG_FAST_METADATA, 0x400000, 0), -EINVAL);
}

TEST_F(St40TxFmdTest, OpsCheckRejectsKBitAboveOne) {
  EXPECT_EQ(ut_txa_ops_check(ST40_TX_FLAG_FAST_METADATA, 0, 2), -EINVAL);
}
