// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter
//
// The raw ingest's wire-timestamp guard, driven through the real reader over a
// loopback socket. The clamp that keeps mpegtsmux fed must not be silent: a
// source rewind or an OBS output restart that resets the epoch is absorbed by
// the clamp, and if only that happened the outgoing timeline would compress
// against real time with nothing to show for it (live L4/L5). So a rewind is
// counted, a large jump-back is named as an epoch reset, and the count reaches
// the status line while the stream is live.

#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "encode/raw_local.h"
#include "encode/socket_compat.h"

#include <catch2/catch_test_macros.hpp>
#include <gst/app/gstappsrc.h>
#include <gst/gst.h>

namespace
{
constexpr std::uint16_t kFramePort = 19400;
constexpr std::uint16_t kStallPort = 19410;
constexpr std::uint16_t kHealthyPort = 19420;

#pragma pack(push, 1)
struct wire_stream_header
{
  std::uint32_t magic;
  std::uint32_t version;
  std::uint32_t width;
  std::uint32_t height;
  std::uint32_t fps_num;
  std::uint32_t fps_den;
  std::uint32_t format;
  std::uint32_t planes;
  std::uint32_t linesize[3];
  std::uint32_t plane_bytes[3];
  std::uint32_t reserved;
  std::uint32_t audio_rate;
  std::uint32_t audio_channels;
  std::uint32_t audio_format;
  std::uint32_t audio_reserved[5];
};

struct wire_frame_header
{
  std::uint64_t timestamp;
  std::uint32_t kind;
  std::uint32_t payload_bytes;
  std::uint32_t units;
  std::uint32_t reserved;
};
#pragma pack(pop)

bool send_all(int fd, const void* buf, std::size_t len)
{
  const auto* p = static_cast<const std::uint8_t*>(buf);
  std::size_t left = len;
  while (left > 0) {
    const auto sent = ::send(fd, p, left, 0);
    if (sent <= 0) {
      return false;
    }
    p += sent;
    left -= static_cast<std::size_t>(sent);
  }
  return true;
}

// One NV12 64x64 frame at a given instant. 64*64 + 2*(32*32) = 6144 bytes.
constexpr std::uint32_t kFrameBytes = 64 * 64 + 2 * (32 * 32);

bool send_video(int fd, std::uint64_t ts_ns)
{
  wire_frame_header fh {};
  fh.timestamp = ts_ns;
  fh.kind = 0;  // video
  fh.payload_bytes = kFrameBytes;
  fh.units = 2;
  if (!send_all(fd, &fh, sizeof(fh))) {
    return false;
  }
  std::vector<std::uint8_t> payload(kFrameBytes, 0);
  return send_all(fd, payload.data(), payload.size());
}

bool send_audio(int fd, std::uint64_t ts_ns)
{
  // 1024 frames, stereo, 4 bytes/sample, planar float32.
  wire_frame_header fh {};
  fh.timestamp = ts_ns;
  fh.kind = 1;  // audio
  fh.payload_bytes = 1024u * 2u * 4u;
  fh.units = 1024;
  if (!send_all(fd, &fh, sizeof(fh))) {
    return false;
  }
  std::vector<std::uint8_t> payload(fh.payload_bytes, 0);
  return send_all(fd, payload.data(), payload.size());
}

int connect_frame_when_ready(std::uint16_t port)
{
  for (int attempt = 0; attempt < 80; ++attempt) {
    obc_socket::start_up();
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
      return fd;
    }
    obc_socket::close_handle(fd);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  return -1;
}

struct harness
{
  GstElement* pipeline = nullptr;
  GstElement* video = nullptr;
  GstElement* audio = nullptr;
  std::vector<std::string> statuses;
  std::vector<std::string> logs;

  bool build()
  {
    gst_init(nullptr, nullptr);
    GError* err = nullptr;
    pipeline = gst_parse_launch(
        "appsrc name=rawvideo is-live=true format=time "
        "caps=video/x-raw,format=NV12,width=64,height=64,framerate=30/1 "
        "! fakesink async=false sync=false "
        "appsrc name=rawaudio is-live=true format=time "
        "caps=audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved "
        "! fakesink async=false sync=false",
        &err);
    if (err != nullptr) {
      g_error_free(err);
    }
    if (pipeline == nullptr) {
      return false;
    }
    video = gst_bin_get_by_name(GST_BIN(pipeline), "rawvideo");
    audio = gst_bin_get_by_name(GST_BIN(pipeline), "rawaudio");
    return video != nullptr && audio != nullptr;
  }

  ~harness()
  {
    if (pipeline != nullptr) {
      gst_element_set_state(pipeline, GST_STATE_NULL);
    }
    if (video != nullptr) {
      gst_object_unref(video);
    }
    if (audio != nullptr) {
      gst_object_unref(audio);
    }
    if (pipeline != nullptr) {
      gst_object_unref(pipeline);
    }
  }
};

wire_stream_header nv12_header()
{
  wire_stream_header hdr {};
  hdr.magic = 0x4F424352u;  // 'OBCR'
  hdr.version = 2u;
  hdr.width = 64;
  hdr.height = 64;
  hdr.fps_num = 30;
  hdr.fps_den = 1;
  hdr.format = 2;  // kObsNv12: two planes, matches the caps above
  hdr.planes = 2;
  hdr.audio_rate = 48000;
  hdr.audio_channels = 2;
  hdr.audio_format = 1;
  return hdr;
}
}  // namespace

TEST_CASE("a wire rewind is counted and reported on the status line",
          "[raw_local][tsguard]")
{
  harness h;
  REQUIRE(h.build());

  auto log_line = [](const std::string&) {};
  auto status_line = [&h](const std::string& msg)
  { h.statuses.push_back(msg); };

  raw_local_input reader(h.video, h.audio, kFramePort, log_line, {},
                         status_line, push_mode::backpressure);
  reader.start();
  const int fd = connect_frame_when_ready(kFramePort);
  REQUIRE(fd >= 0);

  const wire_stream_header hdr = nv12_header();
  REQUIRE(send_all(fd, &hdr, sizeof(hdr)));

  // A steady run, then ONE jump BACK: a rewind, not the odd out-of-order packet
  // the clamp exists for.
  const std::uint64_t base = 1'000'000'000ull;
  REQUIRE(send_video(fd, base));
  REQUIRE(send_video(fd, base + 33'000'000ull));
  REQUIRE(send_video(fd, base + 66'000'000ull));
  std::this_thread::sleep_for(std::chrono::milliseconds(1100));
  REQUIRE(send_video(fd, base + 10'000'000ull));  // rewind 56 ms

  std::this_thread::sleep_for(std::chrono::milliseconds(1200));

  reader.stop();
  obc_socket::close_handle(fd);

  // Before the fix the clamp was silent; now the status line names it.
  bool saw_rewind = false;
  for (const auto& s : h.statuses) {
    if (s.find("rewind") != std::string::npos) {
      saw_rewind = true;
    }
  }
  CHECK(saw_rewind);
}

// A healthy stream must report nothing. OBS stamps both streams from one clock
// but advances them on separate accumulators -- video by the frame interval,
// audio by samples over the sample rate -- so the two interleave with a small
// offset that comes and goes. Watched against ONE shared high-water mark, that
// ordinary offset is a "rewind" on nearly every chunk of whichever stream is
// momentarily behind, and the operator watches a counter climb on a stream with
// nothing wrong with it.
TEST_CASE("interleaved video and audio are not counted as rewinds",
          "[raw_local][tsguard]")
{
  harness h;
  REQUIRE(h.build());

  auto log_line = [&h](const std::string& msg) { h.logs.push_back(msg); };
  auto status_line = [&h](const std::string& msg) {
    h.statuses.push_back(msg);
  };

  raw_local_input reader(h.video, h.audio, kHealthyPort, log_line, {},
                         status_line, push_mode::backpressure);
  reader.start();
  const int fd = connect_frame_when_ready(kHealthyPort);
  REQUIRE(fd >= 0);

  const wire_stream_header hdr = nv12_header();
  REQUIRE(send_all(fd, &hdr, sizeof(hdr)));

  // Video every 33.33 ms, audio every 21.33 ms, and the audio stamps lag the
  // video clock by 12 ms -- the shape OBS actually produces. Every audio chunk
  // but the first lands behind the newest video stamp.
  const std::uint64_t base = 20'000'000'000ull;
  const std::uint64_t audio_lag = 12'000'000ull;
  for (int i = 0; i < 20; ++i) {
    REQUIRE(send_video(fd, base + i * 33'333'333ull));
    for (int a = 0; a < 2; ++a) {
      REQUIRE(send_audio(fd, base + audio_lag + (2 * i + a) * 21'333'333ull));
    }
  }

  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  reader.stop();
  obc_socket::close_handle(fd);

  for (const auto& s : h.statuses) {
    CHECK(s.find("rewind") == std::string::npos);
  }
  for (const auto& l : h.logs) {
    CHECK(l.find("timestamp guard") == std::string::npos);
    CHECK(l.find("jumped back") == std::string::npos);
  }
}

TEST_CASE("a video stall with audio flowing is reported, not silent",
          "[raw_local][tsguard]")
{
  harness h;
  REQUIRE(h.build());

  auto log_line = [](const std::string&) {};
  auto status_line = [&h](const std::string& msg)
  { h.statuses.push_back(msg); };

  raw_local_input reader(h.video, h.audio, kStallPort, log_line, {},
                         status_line, push_mode::backpressure);
  reader.start();
  const int fd = connect_frame_when_ready(kStallPort);
  REQUIRE(fd >= 0);

  const wire_stream_header hdr = nv12_header();
  REQUIRE(send_all(fd, &hdr, sizeof(hdr)));

  const std::uint64_t base = 5'000'000'000ull;
  // Some video, so the reader knows the picture was flowing...
  REQUIRE(send_video(fd, base));
  REQUIRE(send_video(fd, base + 33'000'000ull));
  // ...then audio only, past the 750 ms stall threshold.
  for (int i = 0; i < 40; ++i) {
    REQUIRE(send_audio(fd, base + 66'000'000ull + i * 21'333'333ull));
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
  }

  reader.stop();
  obc_socket::close_handle(fd);

  bool saw_stall = false;
  for (const auto& s : h.statuses) {
    if (s.find("STALLED") != std::string::npos) {
      saw_stall = true;
    }
  }
  // This is the fix for live L10: mpegtsmux keeps emitting audio-only, so
  // without this the operator sees a frozen picture with no fault reported.
  CHECK(saw_stall);
}
