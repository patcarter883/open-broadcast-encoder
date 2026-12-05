// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// The whole send chain, end to end and on its own: the real encode class on the
// Test Source input -> the production RIST sender (transport::setup_rist_sender
// + send_buffer, the exact calls run_loop() makes) -> a real libRIST receiver
// through the rist-cpp wrapper the shipped receiver uses -> the delivered bytes
// demuxed and discovered.
//
// basic_function_test stops at the appsink, so it proves the encoder produces
// valid MPEG-TS. rist_psk_test proves the sender delivers a payload. Neither
// joins the two: the seam between "a buffer leaves the appsink" and "a buffer
// arrives at the receiver" is only exercised on the rig today. This test drives
// that join on loopback and asserts the bytes that survive the wire are still
// valid MPEG-TS carrying H.264 High (4:2:0) + AAC -- so a regression that only
// appears once the stream has crossed RIST (a size the sender mangles, a header
// lost on the first packet) fails here rather than at the venue.
//
// Tagged [live]: it binds a UDP socket and runs real libRIST, so it is not part
// of the fast unit sweep. It needs no display and nothing beyond loopback.

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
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

#include <catch2/catch_test_macros.hpp>

namespace
{
constexpr auto k_pull_timeout = std::chrono::seconds(20);
constexpr std::size_t k_target_bytes = 200'000;

// The Test Source is only useful if these exist; if the box lacks any, the
// answer is "not installed here", not "the chain is broken".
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

// A UDP port the kernel says is free: bind, read the assignment, close.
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

// What a destination's ingest concludes from the delivered bytes, via the same
// GstDiscoverer basic_function_test uses.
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
      fs::temp_directory_path() / "obc_rist_chain_e2e_test.ts";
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
}  // namespace

TEST_CASE("Test Source survives RIST and arrives as valid H.264 High + AAC",
          "[chain][live][integration]")
{
  gst_init(nullptr, nullptr);
  if (!have_encoder_elements()) {
    SKIP("encoder elements (videotestsrc / h264 encoder / fdkaacenc) are not "
         "installed");
  }

  const int port = free_port();
  REQUIRE(port != 0);

  // ---- Receiver (the referee): the shipped rist-cpp wrapper on loopback ----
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
  // Advanced-profile listeners run the connection auth handler; an unset
  // validator rejects every peer. Accept unconditionally, as the receiver does.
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

  // ---- Sender: the PRODUCTION path, the same calls run_loop() makes ----------
  output_config out;
  out.host = "127.0.0.1";
  out.port = port;
  out.streams = 1;
  out.bandwidth = 6000;

  transport sender;
  REQUIRE(sender.setup_rist_sender(out));

  // Mirror run_loop(): pull a buffer off the appsink, send it, promote the
  // encoder to `streaming` on the first one. Stop once enough has crossed.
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
    // run_loop()'s contract: the first buffer that reaches the sender promotes
    // `starting` to `streaming`. Without this the state never advances.
    if (encoder.state.load(std::memory_order_relaxed)
        == encode_state::starting) {
      encoder.state.store(encode_state::streaming,
                          std::memory_order_relaxed);
    }
  }

  // Let the receiver drain what is already in flight before shutting down.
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

  // Something crossed the wire at all (not a handshake that carried no media).
  REQUIRE(delivered.size() > 0);
  // run_loop()'s contract: the first delivered buffer is what turns `starting`
  // into `streaming`; reaching it proves the seam did not stall.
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
