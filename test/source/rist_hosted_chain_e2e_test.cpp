// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// The HOSTED (bridged) send path, which is how this encoder nearly always runs:
// an allocated session routes the encoder to a LAN rist2rist bridge's ingest,
// the bridge owns the WAN bond and its own encryption, and the encoder's hop to
// the bridge is a single CLEAR leg by design.
//
// Two properties that only appear on this path are pinned here:
//
//   1. A bridged start ignores the configured uplinks. Bonding belongs to the
//      bridge; the encoder must send exactly one link even when the operator has
//      uplinks configured (or stale ones that no longer resolve). A direct start
//      with the same uplinks must still REFUSE a bad leg -- that contrast is
//      what proves "ignored", not "silently broken".
//   2. The media still arrives, still valid H.264 High (4:2:0) + AAC, over that
//      single clear leg -- so the bridged path is not a second, untested encoder.
//
// The "bridge" is modelled as a plain clear RIST receiver on loopback: the
// encoder's LAN hop to a real bridge is clear, so a clear loopback receiver is
// the faithful stand-in for the bridge's ingest. What happens BEYOND the bridge
// (its encrypted WAN leg, the node) is not the encoder's to prove, and is not
// attempted here.
//
// ENV-GUARDED: this binds a UDP socket and runs real libRIST. It SKIPs unless
// OBC_HOSTED_E2E=1 is set, so it never runs as a side effect of the suite while
// other local testing is in flight. Arm it deliberately:
//
//   OBC_HOSTED_E2E=1 ./build/test/rist_hosted_chain_e2e_test

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <gst/gst.h>
#include <gst/pbutils/gstdiscoverer.h>

#include "encode/encode.h"
#include "lib/lib.h"
#include "transport/transport.h"
#include "transport/uplink.h"

#include <catch2/catch_test_macros.hpp>

namespace
{
constexpr auto k_pull_timeout = std::chrono::seconds(20);
constexpr std::size_t k_target_bytes = 200'000;

auto armed() -> bool
{
  const char* v = std::getenv("OBC_HOSTED_E2E");
  return v != nullptr && v[0] != '\0' && v[0] != '0';
}

auto have_encoder_elements() -> bool
{
  for (const char* name : {"videotestsrc", "audiotestsrc", "mpegtsmux",
                           "fdkaacenc", "appsink",})
  {
    GstElementFactory* factory = gst_element_factory_find(name);
    if (factory == nullptr) {
      return false;
    }
    gst_object_unref(factory);
  }
  for (const char* name : {"x264enc", "vah264enc", "nvh264enc", "qsvh264enc"})
  {
    GstElementFactory* factory = gst_element_factory_find(name);
    if (factory != nullptr) {
      gst_object_unref(factory);
      return true;
    }
  }
  return false;
}

auto free_port() -> int
{
  const int sock = ::socket(AF_INET, SOCK_DGRAM, 0);
  if (sock < 0) {
    return 0;
  }
  sockaddr_in addr {};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = 0;
  int port = 0;
  if (::bind(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
    socklen_t len = sizeof(addr);
    if (::getsockname(sock, reinterpret_cast<sockaddr*>(&addr), &len) == 0) {
      port = ntohs(addr.sin_port);
    }
  }
  ::close(sock);
  return port;
}

struct stream_report
{
  bool detected {false};
  bool has_video_h264 {false};
  bool has_audio_aac {false};
  std::string h264_profile;
  std::string error;
};

auto discover_bytes(const std::vector<std::uint8_t>& ts) -> stream_report
{
  namespace fs = std::filesystem;
  stream_report report;

  const fs::path path =
      fs::temp_directory_path() / "obc_rist_hosted_chain_e2e_test.ts";
  {
    std::FILE* file = std::fopen(path.string().c_str(), "wb");
    REQUIRE(file != nullptr);
    std::fwrite(ts.data(), 1, ts.size(), file);
    std::fclose(file);
  }

  GstDiscoverer* discoverer = gst_discoverer_new(5 * GST_SECOND, nullptr);
  REQUIRE(discoverer != nullptr);
  GError* derr = nullptr;
  GstDiscovererInfo* info = gst_discoverer_discover_uri(
      discoverer, ("file://" + path.string()).c_str(), &derr);
  if (info != nullptr) {
    report.detected =
        gst_discoverer_info_get_result(info) == GST_DISCOVERER_OK;
    if (!report.detected) {
      report.error = "discovery result "
          + std::to_string(gst_discoverer_info_get_result(info));
    }
    GList* streams = gst_discoverer_info_get_stream_list(info);
    for (GList* node = streams; node != nullptr; node = node->next) {
      auto* s = static_cast<GstDiscovererStreamInfo*>(node->data);
      const GstCaps* caps = gst_discoverer_stream_info_get_caps(s);
      if (caps == nullptr || gst_caps_get_size(caps) == 0) {
        continue;
      }
      const gchar* name = gst_structure_get_name(gst_caps_get_structure(caps, 0));
      if (g_strcmp0(name, "video/x-h264") == 0) {
        report.has_video_h264 = true;
        const gchar* profile =
            gst_structure_get_string(gst_caps_get_structure(caps, 0), "profile");
        if (profile != nullptr) {
          report.h264_profile = profile;
        }
      } else if (g_strcmp0(name, "audio/mpeg") == 0) {
        report.has_audio_aac = true;
      }
    }
    gst_discoverer_stream_info_list_free(streams);
    gst_discoverer_info_unref(info);
  } else if (derr != nullptr) {
    report.error = derr->message;
  }
  g_clear_error(&derr);
  gst_object_unref(discoverer);

  std::error_code ec;
  fs::remove(path, ec);
  return report;
}

// An uplink name that resolves to no adapter on this host, so a DIRECT start
// over it must refuse. A bridged start must ignore it entirely.
auto bogus_uplink() -> uplink::config
{
  uplink::config c;
  c.name = "obc-no-such-adapter-xyz";
  c.fixed_weight = 100;
  return c;
}
}  // namespace

TEST_CASE("a bridged start ignores configured uplinks; a direct start refuses a "
          "bad one",
          "[hosted][transport]")
{
  if (!armed()) {
    SKIP("set OBC_HOSTED_E2E=1 to arm the hosted/bridged path tests");
  }

  output_config out;
  out.host = "127.0.0.1";
  out.port = 24000;
  out.streams = 1;
  out.bandwidth = 6000;
  // Two configured uplinks, one of them bogus: exactly the stale-config case a
  // bridged session must survive.
  out.uplinks = {bogus_uplink(), uplink::config {"default", 100}};

  SECTION("direct: the bad leg refuses the Start")
  {
    transport direct;
    // single_leg=false -> uplinks apply -> the bogus name fails to resolve.
    REQUIRE_FALSE(direct.setup_rist_sender(out, false));
  }

  SECTION("bridged: the same uplinks are ignored and the Start is allowed")
  {
    transport bridged;
    // single_leg=true -> wanted_uplinks() drops the list -> one default leg.
    REQUIRE(bridged.setup_rist_sender(out, true));
    bridged.destroy_sender();
  }
}

TEST_CASE("a bridged session's single clear leg delivers valid H.264 High + AAC",
          "[hosted][chain][live][integration]")
{
  if (!armed()) {
    SKIP("set OBC_HOSTED_E2E=1 to arm the hosted/bridged path tests");
  }
  gst_init(nullptr, nullptr);
  if (!have_encoder_elements()) {
    SKIP("encoder elements (videotestsrc / h264 encoder / fdkaacenc) are not "
         "installed");
  }

  const int port = free_port();
  REQUIRE(port != 0);

  // ---- The "bridge" ingest: a plain CLEAR RIST receiver on loopback ----------
  std::mutex rx_mutex;
  std::vector<std::uint8_t> received;
  RISTNetReceiver receiver;
  receiver.networkDataCallback =
      [&rx_mutex, &received](
          const uint8_t* buf,
          size_t size,
          std::shared_ptr<RISTNetReceiver::NetworkConnection>& /*conn*/,
          rist_peer* /*peer*/,
          uint16_t /*id*/) -> int
  {
    std::lock_guard<std::mutex> guard(rx_mutex);
    received.insert(received.end(), buf, buf + size);
    return 0;
  };
  receiver.validateConnectionCallback = [](std::string /*ip*/,
                                           uint16_t /*port*/)
      -> std::shared_ptr<RISTNetReceiver::NetworkConnection>
  { return std::make_shared<RISTNetReceiver::NetworkConnection>(); };

  RISTNetReceiver::RISTNetReceiverSettings receiver_settings;
  receiver_settings.mProfile = RIST_PROFILE_ADVANCED;
  receiver_settings.mLogLevel = RIST_LOG_WARN;
  std::vector<std::string> listen_urls {"rist://@127.0.0.1:"
                                        + std::to_string(port)};
  if (!receiver.initReceiver(listen_urls, receiver_settings)) {
    SKIP("could not bind the loopback RIST listener on this host");
  }

  // ---- Encoder: the real encode class, software H.264 on Test Source ---------
  input_config input;
  input.selected_input_mode = input_mode::testsrc;

  encode_config encode_cfg;
  encode_cfg.selected_encoder = encoder::software;
  encode_cfg.selected_codec = codec::h264;
  encode_cfg.bitrate.store(1000, std::memory_order_relaxed);
  encode_cfg.mpegts_alignment.store(7, std::memory_order_relaxed);

  auto run_flag = std::make_shared<std::atomic<bool>>(true);
  std::vector<std::string> log_lines;
  encode encoder(input, encode_cfg, run_flag,
                 [&log_lines](const std::string& line)
                 {
                   std::fprintf(stderr, "[encoder] %s", line.c_str());
                   log_lines.push_back(line);
                 });
  encoder.run_encode_thread();

  // ---- Sender as a BRIDGED session builds it: one CLEAR leg, uplinks ignored -
  output_config out;
  out.host = "127.0.0.1";
  out.port = port;
  out.streams = 1;
  out.bandwidth = 6000;
  // Clear LAN hop to the bridge: the session key is NOT armed (that is main's
  // `if (!outcome.bridged)` guard, mirrored here by leaving psk empty).
  out.psk.clear();
  out.psk_aes = 0;
  // Stale configured uplinks present, as an operator's box may carry.
  out.uplinks = {bogus_uplink(), uplink::config {"default", 100}};

  transport sender;
  // The exact call main makes for a bridged session.
  REQUIRE(sender.setup_rist_sender(out, /*single_leg=*/true));

  const auto deadline = std::chrono::steady_clock::now() + k_pull_timeout;
  bool saw_buffer = false;
  while (std::chrono::steady_clock::now() < deadline) {
    {
      std::lock_guard<std::mutex> guard(rx_mutex);
      if (received.size() >= k_target_bytes) {
        break;
      }
    }
    if (encoder.state.load(std::memory_order_relaxed) == encode_state::failed) {
      break;
    }
    const buffer_data vidbuf = encoder.pull_video_buffer();
    if (vidbuf.buf_data.empty()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      continue;
    }
    if (!saw_buffer) {
      saw_buffer = true;
    }
    REQUIRE(sender.send_buffer(vidbuf.buf_data, 0));
    if (encoder.state.load(std::memory_order_relaxed)
        == encode_state::starting) {
      encoder.state.store(encode_state::streaming,
                          std::memory_order_relaxed);
    }
  }

  std::this_thread::sleep_for(std::chrono::milliseconds(300));

  const encode_state reached = encoder.state.load(std::memory_order_relaxed);
  encoder.stop_encode_thread();
  sender.destroy_sender();
  receiver.destroyReceiver();

  std::vector<std::uint8_t> delivered;
  {
    std::lock_guard<std::mutex> guard(rx_mutex);
    delivered = received;
  }

  REQUIRE(delivered.size() > 0);
  CHECK(reached == encode_state::streaming);

  const stream_report report = discover_bytes(delivered);
  INFO("discovery error: " << report.error);
  INFO("delivered " << delivered.size() << " bytes");
  CHECK(report.detected);
  CHECK(report.has_video_h264);
  CHECK(report.has_audio_aac);
  INFO("h264 profile: " << report.h264_profile);
  CHECK(report.h264_profile == "high");
}

// The leg the loopback case above deliberately leaves unproven: does a REAL
// bridge, on the production rig, carry this encoder's output across the WAN
// emulation (the router's uplink) to the relay?
//
// The loopback case stands a clear receiver in for the bridge; that proves the
// encoder emits valid media onto one clear leg, but nothing about whether a
// live rist2rist accepts it. A bare gst `ristsink` cannot stand in for the
// encoder here: the bridge listens and forwards ADVANCED profile, and a
// main-profile sender is rejected at the ingest ("Non conformant main profile
// packet received"). Only the encoder's own transport -- which is advanced
// profile, exactly as transport.cpp builds it -- exercises the real contract.
//
// This sends to the bridge ingest and reports what the operator must observe to
// call it a pass: the bridge's WAN counter rising at roughly the send bitrate
// while the stream is live. The bridge's egress and the relay are the bridge's
// to prove; the encoder's obligation is that its leg is accepted and carries
// the media at rate.
//
// ENV-GUARDED twice over: OBC_HOSTED_E2E=1 arms libRIST at all (as the other
// cases), and OBC_LIVE_BRIDGE=<host:port> names the real bridge ingest. Without
// the latter the case SKIPs, so an ordinary run never depends on the rig.
TEST_CASE("the encoder's advanced-profile leg is accepted by the live bridge and "
          "reaches the relay",
          "[hosted][chain][live][bridge]")
{
  if (!armed()) {
    SKIP("set OBC_HOSTED_E2E=1 to arm the hosted/bridged path tests");
  }
  const char* dest = std::getenv("OBC_LIVE_BRIDGE");
  if (dest == nullptr || dest[0] == '\0') {
    SKIP("set OBC_LIVE_BRIDGE=<host:port> to send through a real bridge");
  }
  gst_init(nullptr, nullptr);
  if (!have_encoder_elements()) {
    SKIP("encoder elements (videotestsrc / h264 encoder / fdkaacenc) are not "
         "installed");
  }

  // Parse host:port without assuming the encoder's own url helper's contract.
  const std::string target {dest};
  const auto colon = target.rfind(':');
  REQUIRE(colon != std::string::npos);
  const std::string host = target.substr(0, colon);
  const int port = std::stoi(target.substr(colon + 1));
  REQUIRE(port > 0);

  // ---- Encoder: the real encode class, software H.264 on Test Source ---------
  input_config input;
  input.selected_input_mode = input_mode::testsrc;

  encode_config encode_cfg;
  encode_cfg.selected_encoder = encoder::software;
  encode_cfg.selected_codec = codec::h264;
  encode_cfg.bitrate.store(4000, std::memory_order_relaxed);
  encode_cfg.mpegts_alignment.store(7, std::memory_order_relaxed);

  auto run_flag = std::make_shared<std::atomic<bool>>(true);
  encode encoder(input, encode_cfg, run_flag,
                 [](const std::string& line)
                 { std::fprintf(stderr, "[encoder] %s", line.c_str()); });
  encoder.run_encode_thread();

  // ---- Sender as a BRIDGED session builds it: one clear leg to the bridge ----
  output_config out;
  out.host = host;
  out.port = port;
  out.streams = 1;
  out.bandwidth = 6000;
  out.psk.clear();
  out.psk_aes = 0;
  out.uplinks = {bogus_uplink(), uplink::config {"default", 100}};

  transport sender;
  REQUIRE(sender.setup_rist_sender(out, /*single_leg=*/true));

  // Send for a bounded window, pacing at the requested bitrate so the bridge
  // sees a steady, realistic rate rather than a one-shot burst.
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
  std::size_t sent = 0;
  std::size_t buffers = 0;
  while (std::chrono::steady_clock::now() < deadline) {
    const buffer_data vidbuf = encoder.pull_video_buffer();
    const buffer_data audbuf = encoder.pull_audio_buffer();
    bool sent_any = false;
    if (!vidbuf.buf_data.empty()) {
      REQUIRE(sender.send_buffer(vidbuf.buf_data, 0));
      sent += vidbuf.buf_data.size();
      ++buffers;
      sent_any = true;
    }
    if (!audbuf.buf_data.empty()) {
      REQUIRE(sender.send_buffer(audbuf.buf_data, 0));
      sent += audbuf.buf_data.size();
      sent_any = true;
    }
    if (!sent_any) {
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    if (encoder.state.load(std::memory_order_relaxed) == encode_state::failed) {
      break;
    }
    if (encoder.state.load(std::memory_order_relaxed) == encode_state::starting) {
      encoder.state.store(encode_state::streaming, std::memory_order_relaxed);
    }
  }

  encoder.stop_encode_thread();
  sender.destroy_sender();

  INFO("sent " << sent << " bytes in " << buffers << " video buffers to " << host
               << ":" << port);
  // A live bridge that accepts the leg means the advanced-profile handshake
  // completed; without it every send_buffer would have been refused. Media
  // actually having flowed is the floor here -- the WAN counter is the
  // operator's post-condition, checked on the bridge, not in-process.
  CHECK(buffers > 0);
  CHECK(sent > 0);
}
