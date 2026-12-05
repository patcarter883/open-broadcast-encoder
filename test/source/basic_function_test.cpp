// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter
//
// Basic-function of the encode path, end to end and on its own: the real encode
// class, the Test Source input (videotestsrc smpte + audiotestsrc), NO router
// bridge and NO RIST sender -- the buffers are pulled straight off the appsinks.
// This is the shape an operator uses to prove "the box encodes" before putting
// a camera and a destination in front of it, so the test asserts the same
// things their eyes would: the pipeline reaches streaming, video and audio both
// come out, and what comes out is valid MPEG-TS carrying H.264 video and AAC
// audio -- not merely "some bytes moved".
//
// It is deliberately not a unit test of a helper: it is the integration that
// stitches encode.cpp's fragment builders, ts_mux and the sync clock together,
// which no header-only test can reach. Skipped rather than failed when the
// elements are absent, so a dev box without the GStreamer plugins stays green.

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <gst/gst.h>
#include <gst/pbutils/gstdiscoverer.h>

#include "encode/encode.h"
#include "lib/lib.h"

#include <catch2/catch_test_macros.hpp>

namespace
{
// Producing an SPS/PPS and an AAC sequence header takes a few GOPs of frames;
// this is far longer than that, yet still bounded so a hung pipeline fails the
// test rather than the suite.
constexpr auto k_pull_timeout = std::chrono::seconds(20);

constexpr std::uint8_t k_ts_sync = 0x47;
constexpr std::size_t k_ts_packet = 188;

// The Test Source is only useful if these exist; if the box lacks any, the
// answer is "not installed here", not "the encoder is broken".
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
  // Any one H.264 encoder is enough.
  for (const char* name : {"x264enc", "vah264enc", "openh264enc"})
  {
    GstElementFactory* factory = gst_element_factory_find(name);
    if (factory != nullptr) {
      gst_object_unref(factory);
      return true;
    }
  }
  return false;
}

// Every buffer must start on a TS sync byte and be a whole number of packets.
auto looks_like_mpegts(const std::vector<std::uint8_t>& data) -> bool
{
  if (data.size() < k_ts_packet || (data.size() % k_ts_packet) != 0) {
    return false;
  }
  for (std::size_t offset = 0; offset < data.size(); offset += k_ts_packet) {
    if (data[offset] != k_ts_sync) {
      return false;
    }
  }
  return true;
}

// Whether the pulled bytes form an MPEG-TS that a real demuxer accepts and can
// identify, and -- when they do -- the video's profile and chroma as a strict
// destination sees them. GstDiscoverer is what gst-discoverer and most ingest
// validation run, so this asserts the same judgement the far end will make
// rather than a hand-rolled byte inspection.
struct stream_report
{
  bool detected {false};
  bool has_video_h264 {false};
  bool has_audio_aac {false};
  std::string h264_profile;   // e.g. "high", "high-4:4:4"
  std::string error;
};

auto discover_streams(const std::vector<std::uint8_t>& ts) -> stream_report
{
  namespace fs = std::filesystem;
  stream_report report;

  const fs::path path = fs::temp_directory_path() / "obc_basic_function_test.ts";
  {
    std::FILE* file = std::fopen(path.string().c_str(), "wb");
    REQUIRE(file != nullptr);
    std::fwrite(ts.data(), 1, ts.size(), file);
    std::fclose(file);
  }

  GstDiscoverer* discoverer = gst_discoverer_new(5 * GST_SECOND, nullptr);
  REQUIRE(discoverer != nullptr);
  GError* derr = nullptr;
  GstDiscovererInfo* info =
      gst_discoverer_discover_uri(discoverer, ("file://" + path.string()).c_str(),
                                  &derr);
  if (info != nullptr) {
    report.detected =
        gst_discoverer_info_get_result(info) == GST_DISCOVERER_OK;
    if (!report.detected) {
      GstDiscovererResult r = gst_discoverer_info_get_result(info);
      report.error = ("discovery result " + std::to_string(r));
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


TEST_CASE("Test Source encodes to valid MPEG-TS with H.264 + AAC, no bridge",
          "[basic_function][integration]")
{
  gst_init(nullptr, nullptr);
  if (!have_encoder_elements()) {
    SKIP("encoder elements (videotestsrc / h264 encoder / fdkaacenc) are not "
         "installed");
  }

  // The Test Source input, exactly as the UI's "Test Source" sets it. No
  // selected_input, no listen port: nothing to dial, nothing to listen on,
  // which is what "no router bridge" means for the encode path.
  input_config input;
  input.selected_input_mode = input_mode::testsrc;

  // Software H.264 at a low rate: no GPU, no driver, the same code path the box
  // runs when a hardware encoder is unavailable. The output is what matters, not
  // which encoder produced it.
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

  // Mirror run_loop()'s contract, because that is what promotes the encoder out
  // of `starting`: it pulls a buffer off the mux sink and, on the first
  // non-empty one, records `streaming`. There is one sink, not two -- the audio
  // branch is muxed into the same MPEG-TS that arrives on `video_sink`, so the
  // bytes below carry both elementary streams (proven by the demux at the end).
  std::vector<std::uint8_t> video_bytes;
  bool any_bad_video = false;
  bool saw_buffer = false;

  const auto pull_deadline = std::chrono::steady_clock::now() + k_pull_timeout;
  std::size_t buffers = 0;
  while (std::chrono::steady_clock::now() < pull_deadline
         && video_bytes.size() < 200'000)
  {
    const buffer_data video = encoder.pull_video_buffer();
    if (video.buf_data.empty()) {
      if (encoder.state.load(std::memory_order_relaxed)
          == encode_state::failed)
      {
        break;  // a pipeline error ends it, do not spin to the deadline
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      continue;
    }
    ++buffers;
    if (!saw_buffer) {
      saw_buffer = true;
      encoder.state.store(encode_state::streaming, std::memory_order_relaxed);
    }
    if (!looks_like_mpegts(video.buf_data)) {
      any_bad_video = true;
    }
    video_bytes.insert(video_bytes.end(), video.buf_data.begin(),
                       video.buf_data.end());
    if (buffers > 400) {
      break;  // plenty; do not pull the whole live stream
    }
  }

  const encode_state reached = encoder.state.load(std::memory_order_relaxed);
  encoder.stop_encode_thread();

  INFO("encode state reached: " << encode_state_text(reached));
  for (const std::string& line : log_lines) {
    INFO("encoder log: " << line);
  }

  REQUIRE(saw_buffer);
  REQUIRE(reached == encode_state::streaming);
  REQUIRE_FALSE(video_bytes.empty());
  REQUIRE_FALSE(any_bad_video);
  CHECK(video_bytes.size() > 200'000);  // real frames, not a header stub

  // What came out is a stream a real demuxer accepts, carrying both elementary
  // streams -- the same test the receiver's ingest performs, and the only place
  // audio can be asserted since it shares the one muxed TS.
  const stream_report report = discover_streams(video_bytes);
  INFO("discovery error: " << report.error);
  CHECK(report.detected);
  CHECK(report.has_video_h264);
  CHECK(report.has_audio_aac);

  // The picture must be High profile (4:2:0): the format every RTMP ingest
  // point and hardware decoder accepts. A 4:4:4 or 4:2:2 stream passes the
  // "is it valid TS" checks above yet is refused downstream, so the encoded
  // profile is asserted as a real demuxer/discoverer reports it -- the same
  // judgement the far end makes.
  INFO("h264 profile: " << report.h264_profile);
  CHECK(report.h264_profile == "high");
}
