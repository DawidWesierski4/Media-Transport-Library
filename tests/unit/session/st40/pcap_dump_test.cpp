/* SPDX-License-Identifier: BSD-3-Clause
 * Copyright(c) 2026 Intel Corporation
 *
 * ST40 RX USDT rx_pcap_dump, with the harness standing in for an attached tracer:
 * attaching dumps each session port's packets, as they arrived on the wire, to a
 * pcapng file in the working directory.
 *
 * Build: meson setup build_unit -Denable_unit_tests=true && ninja -C build_unit
 * Run:   ./build_unit/tests/unit/UnitTest --gtest_filter='*St40RxPcapDump*'
 */

#include <dirent.h>
#include <gtest/gtest.h>
#include <limits.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>
#include <regex>
#include <string>
#include <vector>

#include "session/st40/st40_rx_test_base.h"

namespace {
constexpr size_t kEthIpUdpLen = 42;
constexpr uint32_t kEnhancedPacketBlock = 6;
constexpr uint32_t kDit = 0x123456;

void append_be16(std::vector<uint8_t>& pkt, uint16_t v) {
  pkt.push_back(static_cast<uint8_t>(v >> 8));
  pkt.push_back(static_cast<uint8_t>(v));
}

void append_be32(std::vector<uint8_t>& pkt, uint32_t v) {
  append_be16(pkt, static_cast<uint16_t>(v >> 16));
  append_be16(pkt, static_cast<uint16_t>(v));
}

std::vector<uint8_t> rtp_header(uint16_t seq) {
  std::vector<uint8_t> pkt = {0x80, 0};
  append_be16(pkt, seq);
  append_be32(pkt, 1000); /* timestamp */
  append_be32(pkt, 0);    /* ssrc */
  return pkt;
}

/* RFC 8331 header with ANC_Count 1, whose first word is not a byte palindrome. */
std::vector<uint8_t> rfc8331_packet(uint16_t seq, uint8_t fill = 0xa5,
                                    uint16_t payload_len = 8) {
  auto pkt = rtp_header(seq);
  append_be16(pkt, 0); /* extended sequence number */
  append_be16(pkt, payload_len);
  append_be32(pkt, 1u << 24);
  pkt.insert(pkt.end(), payload_len, fill);
  return pkt;
}

/* One data item of `contents_len` bytes, zero-padded to a word. */
std::vector<uint8_t> fmd_packet(uint16_t seq, uint16_t contents_len) {
  uint32_t words = (contents_len + 3) / 4;
  auto pkt = rtp_header(seq);
  if (!contents_len) return pkt;
  append_be32(pkt, (kDit << 10) | words);
  for (uint16_t i = 0; i < contents_len; i++) pkt.push_back(static_cast<uint8_t>(i));
  pkt.resize(pkt.size() + words * 4 - contents_len, 0);
  return pkt;
}

std::vector<std::vector<uint8_t>> pcapng_packets(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  std::vector<uint8_t> buf((std::istreambuf_iterator<char>(f)),
                           std::istreambuf_iterator<char>());
  std::vector<std::vector<uint8_t>> pkts;
  for (size_t off = 0; off + 12 <= buf.size();) {
    uint32_t type, len, cap;
    memcpy(&type, &buf[off], sizeof(type));
    memcpy(&len, &buf[off + 4], sizeof(len));
    if (len < 12 || off + len > buf.size()) break;
    if (type == kEnhancedPacketBlock && len >= 32) {
      memcpy(&cap, &buf[off + 20], sizeof(cap));
      if (28 + cap <= len)
        pkts.emplace_back(buf.begin() + off + 28, buf.begin() + off + 28 + cap);
    }
    off += len;
  }
  return pkts;
}

std::vector<uint8_t> rtp_of(const std::vector<uint8_t>& frame) {
  if (frame.size() < kEthIpUdpLen) return {};
  return std::vector<uint8_t>(frame.begin() + kEthIpUdpLen, frame.end());
}
}  // namespace

class St40RxPcapDumpTest : public St40RxBaseTest {
 protected:
  static bool null_port_;
  std::string cwd_;
  std::string dir_;

  static void SetUpTestSuite() {
    null_port_ = ut40_null_port_add() == 0;
  }

  static void TearDownTestSuite() {
    ut40_null_port_remove();
    null_port_ = false;
  }

  void SetUp() override {
    St40RxBaseTest::SetUp();
    ut40_usdt_rx_pcap_dump_reset();
    if (!ut40_has_pcapng()) GTEST_SKIP() << "DPDK has no pcapng RX timestamp support";
    if (!null_port_) GTEST_SKIP() << "net_null vdev hot-plug failed";
    ASSERT_EQ(ut40_tasklet_setup(ctx_), 0);

    char cwd[PATH_MAX];
    ASSERT_NE(getcwd(cwd, sizeof(cwd)), nullptr);
    cwd_ = cwd;
    char dir[] = "/tmp/ut40_pcap_XXXXXX";
    ASSERT_NE(mkdtemp(dir), nullptr);
    dir_ = dir;
    ASSERT_EQ(chdir(dir), 0);
  }

  void TearDown() override {
    ut40_usdt_attach_rx_pcap_dump(false);
    if (ctx_) ut40_tasklet_run(ctx_);
    if (!cwd_.empty()) {
      EXPECT_EQ(chdir(cwd_.c_str()), 0);
    }
    if (!dir_.empty()) {
      for (const auto& name : files(dir_)) {
        std::string path = dir_ + "/" + name;
        if (unlink(path.c_str())) rmdir(path.c_str());
      }
      rmdir(dir_.c_str());
    }
    ut40_usdt_rx_pcap_dump_reset();
    St40RxBaseTest::TearDown();
  }

  static std::vector<std::string> files(const std::string& dir) {
    std::vector<std::string> names;
    DIR* d = opendir(dir.c_str());
    if (!d) return names;
    while (struct dirent* e = readdir(d)) {
      if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) names.push_back(e->d_name);
    }
    closedir(d);
    return names;
  }

  std::vector<std::string> files() {
    return files(dir_);
  }

  void rx(const std::vector<uint8_t>& pkt, enum mtl_session_port port) {
    ASSERT_EQ(ut40_tasklet_rx_rtp_bytes(ctx_, pkt.data(),
                                        static_cast<uint16_t>(pkt.size()), port),
              0);
  }

  void detach_probe() {
    ut40_usdt_attach_rx_pcap_dump(false);
    ut40_tasklet_run(ctx_);
  }

  std::vector<std::vector<uint8_t>> captured(enum mtl_session_port port) {
    return pcapng_packets(ut40_pcap_file_name(ctx_, port));
  }
};

bool St40RxPcapDumpTest::null_port_ = false;

TEST_F(St40RxPcapDumpTest, NoCaptureWhileProbeDetached) {
  rx(rfc8331_packet(0), MTL_SESSION_PORT_P);
  rx(rfc8331_packet(0), MTL_SESSION_PORT_R);

  EXPECT_TRUE(files().empty());
}

/* The file name carries the 300 packets the dump is sized for. */
TEST_F(St40RxPcapDumpTest, ProbeAttachOpensOneFilePerSessionPort) {
  ut40_usdt_attach_rx_pcap_dump(true);
  ut40_tasklet_run(ctx_);

  auto names = files();
  ASSERT_EQ(names.size(), 2u);
  for (int p = 0; p < 2; p++) {
    std::string name = ut40_pcap_file_name(ctx_, static_cast<enum mtl_session_port>(p));
    EXPECT_TRUE(std::regex_match(
        name, std::regex("st40rx_s0p" + std::to_string(p) + "_300_\\w{6}\\.pcapng")))
        << name;
    EXPECT_NE(std::find(names.begin(), names.end(), name), names.end()) << name;
  }
}

/* 300 packets: 5 s of a 60 fps stream at one packet per frame. */
TEST_F(St40RxPcapDumpTest, CaptureCompletesAfterThreeHundredPackets) {
  ut40_usdt_attach_rx_pcap_dump(true);
  for (uint16_t seq = 0; seq < 300; seq++) rx(rfc8331_packet(seq), MTL_SESSION_PORT_P);
  EXPECT_EQ(ut40_usdt_rx_pcap_dump_fires(MTL_SESSION_PORT_P), 0);

  rx(rfc8331_packet(300), MTL_SESSION_PORT_P);

  EXPECT_EQ(ut40_usdt_rx_pcap_dump_fires(MTL_SESSION_PORT_P), 1);
  EXPECT_EQ(ut40_usdt_rx_pcap_dump_pkts(MTL_SESSION_PORT_P), 300u);
  EXPECT_STREQ(ut40_usdt_rx_pcap_dump_file(MTL_SESSION_PORT_P),
               ut40_pcap_file_name(ctx_, MTL_SESSION_PORT_P));
  EXPECT_EQ(captured(MTL_SESSION_PORT_P).size(), 300u);
}

TEST_F(St40RxPcapDumpTest, StatIntervalReportsTheDumpInProgress) {
  ut40_usdt_attach_rx_pcap_dump(true);
  rx(rfc8331_packet(0), MTL_SESSION_PORT_P);
  rx(rfc8331_packet(1), MTL_SESSION_PORT_P);

  ut40_invoke_rx_ancillary_session_stat(ctx_);

  EXPECT_EQ(ut40_usdt_rx_pcap_dump_fires(MTL_SESSION_PORT_P), 1);
  EXPECT_EQ(ut40_usdt_rx_pcap_dump_pkts(MTL_SESSION_PORT_P), 2u);
  EXPECT_STREQ(ut40_usdt_rx_pcap_dump_file(MTL_SESSION_PORT_P),
               ut40_pcap_file_name(ctx_, MTL_SESSION_PORT_P));
}

TEST_F(St40RxPcapDumpTest, ProbeDetachEndsTheDump) {
  ut40_usdt_attach_rx_pcap_dump(true);
  for (uint16_t seq = 0; seq < 3; seq++) rx(rfc8331_packet(seq), MTL_SESSION_PORT_P);

  detach_probe();
  rx(rfc8331_packet(3), MTL_SESSION_PORT_P);

  EXPECT_EQ(captured(MTL_SESSION_PORT_P).size(), 3u);
}

TEST_F(St40RxPcapDumpTest, ReattachStartsANewDump) {
  ut40_usdt_attach_rx_pcap_dump(true);
  rx(rfc8331_packet(0), MTL_SESSION_PORT_P);
  detach_probe();
  std::string first = ut40_pcap_file_name(ctx_, MTL_SESSION_PORT_P);

  ut40_usdt_attach_rx_pcap_dump(true);
  rx(rfc8331_packet(1), MTL_SESSION_PORT_P);
  detach_probe();

  EXPECT_NE(ut40_pcap_file_name(ctx_, MTL_SESSION_PORT_P), first);
  EXPECT_EQ(captured(MTL_SESSION_PORT_P).size(), 1u);
  EXPECT_EQ(pcapng_packets(first).size(), 1u);
}

TEST_F(St40RxPcapDumpTest, SessionFreeClosesTheDump) {
  ut40_usdt_attach_rx_pcap_dump(true);
  rx(rfc8331_packet(0), MTL_SESSION_PORT_P);
  rx(rfc8331_packet(1), MTL_SESSION_PORT_P);

  ut40_session_uinit(ctx_);

  EXPECT_EQ(ut40_usdt_rx_pcap_dump_fires(MTL_SESSION_PORT_P), 1);
  EXPECT_EQ(ut40_usdt_rx_pcap_dump_pkts(MTL_SESSION_PORT_P), 2u);
  EXPECT_EQ(captured(MTL_SESSION_PORT_P).size(), 2u);
}

TEST_F(St40RxPcapDumpTest, UnwritableWorkingDirectoryStartsNoDump) {
  if (geteuid() == 0) GTEST_SKIP() << "root writes through a 0500 directory";
  std::string ro = dir_ + "/ro";
  ASSERT_EQ(mkdir(ro.c_str(), 0500), 0);
  ASSERT_EQ(chdir(ro.c_str()), 0);

  ut40_usdt_attach_rx_pcap_dump(true);
  rx(rfc8331_packet(0), MTL_SESSION_PORT_P);
  detach_probe();

  EXPECT_TRUE(files(ro).empty());
  EXPECT_EQ(ut40_usdt_rx_pcap_dump_fires(MTL_SESSION_PORT_P), 0);
}

TEST_F(St40RxPcapDumpTest, PcapOpenFailureLeavesNoFile) {
  ut40_pcap_open_fail(true);
  ut40_usdt_attach_rx_pcap_dump(true);
  rx(rfc8331_packet(0), MTL_SESSION_PORT_P);
  detach_probe();

  EXPECT_TRUE(files().empty());
  EXPECT_EQ(ut40_usdt_rx_pcap_dump_fires(MTL_SESSION_PORT_P), 0);
}

/* The R copy is a redundant duplicate the session drops, after its port captured it. */
TEST_F(St40RxPcapDumpTest, EachPortCapturesItsOwnPackets) {
  auto on_p = rfc8331_packet(7, 0xaa);
  auto on_r = rfc8331_packet(7, 0xbb);
  ut40_usdt_attach_rx_pcap_dump(true);
  rx(on_p, MTL_SESSION_PORT_P);
  rx(on_r, MTL_SESSION_PORT_R);
  detach_probe();

  auto got_p = captured(MTL_SESSION_PORT_P);
  auto got_r = captured(MTL_SESSION_PORT_R);
  ASSERT_EQ(got_p.size(), 1u);
  ASSERT_EQ(got_r.size(), 1u);
  EXPECT_EQ(rtp_of(got_p[0]), on_p);
  EXPECT_EQ(rtp_of(got_r[0]), on_r);
}

struct St40PcapWireCase {
  const char* name;
  bool fmd;
  bool frame_level;
};

void PrintTo(const St40PcapWireCase& c, std::ostream* os) {
  *os << c.name;
}

class St40RxPcapDumpWireTest : public St40RxPcapDumpTest,
                               public ::testing::WithParamInterface<St40PcapWireCase> {
 protected:
  bool frame_pool_ = false;

  void SetUp() override {
    St40RxPcapDumpTest::SetUp();
    if (IsSkipped() || HasFatalFailure()) return;
    if (GetParam().fmd) ut40_ctx_set_fmd(ctx_);
    if (GetParam().frame_level) {
      ut40_captured_reset();
      ut40_setup_frame_pool(ctx_, 4, 256);
      frame_pool_ = true;
    }
  }

  void TearDown() override {
    if (frame_pool_) ut40_teardown_frame_pool(ctx_);
    St40RxPcapDumpTest::TearDown();
  }
};

/* RFC 8331 RX swaps the first header word in place; the capture must predate that. */
TEST_P(St40RxPcapDumpWireTest, CapturedPacketIsTheWireBytes) {
  auto sent = GetParam().fmd ? fmd_packet(0, 8) : rfc8331_packet(0);
  ut40_usdt_attach_rx_pcap_dump(true);
  rx(sent, MTL_SESSION_PORT_P);
  detach_probe();

  auto got = captured(MTL_SESSION_PORT_P);
  ASSERT_EQ(got.size(), 1u);
  ASSERT_EQ(got[0].size(), kEthIpUdpLen + sent.size());
  EXPECT_EQ(rtp_of(got[0]), sent);
}

INSTANTIATE_TEST_SUITE_P(
    Modes, St40RxPcapDumpWireTest,
    ::testing::Values(St40PcapWireCase{"Rfc8331RtpLevel", false, false},
                      St40PcapWireCase{"Rfc8331FrameLevel", false, true},
                      St40PcapWireCase{"FmdRtpLevel", true, false},
                      St40PcapWireCase{"FmdFrameLevel", true, true}),
    [](const ::testing::TestParamInfo<St40PcapWireCase>& info) {
      return std::string(info.param.name);
    });
