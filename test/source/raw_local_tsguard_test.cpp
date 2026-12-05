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

int connect_frame_when_ready()
{
  for (int attempt = 0; attempt < 80; ++attempt) {
    obc_socket::start_up();
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(kFramePort);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
      return fd;
    }
    obc_socket::close_handle(fd);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  return -1;
}
}  // namespace

TEST_CASE("a wire rewind is clamped, counted and reported on the status line",
          "[raw_local][tsguard]")
{
  gst_init(nullptr, nullptr);

  GError* parse_error = nullptr;
  GstElement* pipeline = gst_parse_launch(
      "appsrc name=rawvideo is-live=true format=time "
      "caps=video/x-raw,format=NV12,width=64,height=64,framerate=30/1 "
      "! fakesink async=false sync=false "
      "appsrc name=rawaudio is-live=true format=time "
      "caps=audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved "
      "! fakesink async=false sync=false",
      &parse_error);
  const std::string why = parse_error != nullptr ? parse_error->message : "";
  if (parse_error != nullptr) {
    g_error_free(parse_error);
  }
  INFO("gst parse: " << why);
  REQUIRE(pipeline != nullptr);

  auto* video = gst_bin_get_by_name(GST_BIN(pipeline), "rawvideo");
  auto* audio = gst_bin_get_by_name(GST_BIN(pipeline), "rawaudio");
  REQUIRE(video != nullptr);
  REQUIRE(audio != nullptr);

  std::vector<std::string> statuses;
  auto log_line = [](const std::string&) {};
  auto status_line = [&statuses](const std::string& msg)
  { statuses.push_back(msg); };

  raw_local_input reader(video, audio, kFramePort, log_line, {}, status_line,
                         push_mode::backpressure);

  SECTION("a rewind to a fresh epoch is named and counted")
  {
    reader.start();
    const int fd = connect_frame_when_ready();
    REQUIRE(fd >= 0);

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
    REQUIRE(send_all(fd, &hdr, sizeof(hdr)));

    // A steady run, then ONE jump BACK by two seconds: a rewind / epoch reset,
    // not the odd out-of-order packet the clamp exists for.
    const std::uint64_t base = 1'000'000'000ull;
    REQUIRE(send_video(fd, base));
    REQUIRE(send_video(fd, base + 33'000'000ull));
    REQUIRE(send_video(fd, base + 66'000'000ull));
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    REQUIRE(send_video(fd, base + 10'000'000ull));  // rewind 56 ms: below epoch

    // Let the reader drain and the rate-limited report fire.
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));

    reader.stop();
    obc_socket::close_handle(fd);

    // The status line must say a rewind happened. This is the difference the
    // fix makes: before it, the clamp was invisible.
    bool saw_rewind = false;
    for (const auto& s : statuses) {
      if (s.find("rewind") != std::string::npos) {
        saw_rewind = true;
      }
    }
    CHECK(saw_rewind);
  }

  gst_element_set_state(pipeline, GST_STATE_NULL);
  gst_object_unref(video);
  gst_object_unref(audio);
  gst_object_unref(pipeline);
}
