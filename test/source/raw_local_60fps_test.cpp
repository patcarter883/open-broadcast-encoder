// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// The raw_local (OBS PGM) ingest under a 60 fps load.
//
// Every other test drives the encoder's own Test Source, which is 1080p30. The
// production input is the OBS raw output at the event's rate, and at 60 fps the
// loopback leg moves ~250 MB/s of YUYV -- 1920*1080*2 bytes * 60. That is the
// one place a 60 fps event can silently lose frames that a 30 fps test never
// exercises: raw_local runs in push_mode::backpressure, so if the reader cannot
// keep the appsrc fed the stream is ENDED, not thinned. A 60 fps run that
// "works" at 30 does not prove the hot loop keeps up.
//
// So this drives the reader exactly as the wire does -- the same 92-byte stream
// header and 24-byte frame headers the OBS plugin writes -- but at 1080p60, and
// asserts that what was sent on the socket arrives at the two appsrcs 1:1.
//
// ENV-GUARDED like the other integration cases: it opens a real TCP listener
// and pushes hundreds of MB, so it SKIPs unless OBC_RAW_60FPS=1.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <gst/gst.h>

#include "encode/raw_local.h"

#include <catch2/catch_test_macros.hpp>

namespace
{
constexpr std::uint32_t kMagic = 0x4F424352u;  // 'OBCR'
constexpr std::uint32_t kVersion = 2u;
constexpr std::uint32_t kKindVideo = 0u;
constexpr std::uint32_t kObsYuy2 = 4u;  // OBS VIDEO_FORMAT_YUY2, 4:2:2 packed

auto armed() -> bool
{
  const char* v = std::getenv("OBC_RAW_60FPS");
  return v != nullptr && v[0] != '\0' && v[0] != '0';
}

#pragma pack(push, 1)
struct stream_header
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

struct frame_header
{
  std::uint64_t timestamp;
  std::uint32_t kind;
  std::uint32_t payload_bytes;
  std::uint32_t units;
  std::uint32_t reserved;
};
#pragma pack(pop)

static_assert(sizeof(stream_header) == 92, "header must mirror raw-output.c");
static_assert(sizeof(frame_header) == 24, "frame header must mirror raw-output.c");

auto write_all(int fd, const void* buf, std::size_t len) -> bool
{
  const auto* p = static_cast<const std::uint8_t*>(buf);
  std::size_t off = 0;
  while (off < len)
  {
    const ssize_t n = ::send(fd, p + off, len - off, MSG_NOSIGNAL);
    if (n <= 0)
    {
      // A blocked/short send must not wedge the client thread past the test's
      // join; treat it as the stream ending, the same shape backpressure takes.
      return false;
    }
    off += static_cast<std::size_t>(n);
  }
  return true;
}

struct counter
{
  std::atomic<std::uint64_t> buffers {0};
};

auto attach_probe(GstElement* appsrc, counter* c)
{
  GstPad* pad = gst_element_get_static_pad(appsrc, "src");
  gst_pad_add_probe(
      pad, GST_PAD_PROBE_TYPE_BUFFER,
      [](GstPad*, GstPadProbeInfo*, gpointer user) -> GstPadProbeReturn
      {
        static_cast<counter*>(user)->buffers.fetch_add(1,
                                                       std::memory_order_relaxed);
        return GST_PAD_PROBE_OK;
      },
      c, nullptr);
  gst_object_unref(pad);
}
}  // namespace

TEST_CASE("the OBS raw ingest carries 1080p60 one-to-one, no frames lost",
          "[raw][live][60fps]")
{
  if (!armed())
  {
    SKIP("set OBC_RAW_60FPS=1 to drive the OBS ingest at 1080p60");
  }
  gst_init(nullptr, nullptr);

  constexpr std::uint32_t width = 1920;
  constexpr std::uint32_t height = 1080;
  constexpr std::uint32_t fps = 60;
  constexpr std::uint32_t frames = 240;  // 4 s of 60 fps
  const std::uint32_t frame_bytes = width * height * 2;  // YUY2

  // ---- Minimal pipeline standing in for the encode path's two appsrcs --------
  GstElement* pipeline = gst_pipeline_new("raw60");
  GstElement* vsrc = gst_element_factory_make("appsrc", "video_src");
  GstElement* asrc = gst_element_factory_make("appsrc", "audio_src");
  GstElement* vsink = gst_element_factory_make("fakesink", "vsink");
  GstElement* asink = gst_element_factory_make("fakesink", "asink");
  REQUIRE(pipeline != nullptr);
  REQUIRE(vsrc != nullptr);
  REQUIRE(asrc != nullptr);
  REQUIRE(vsink != nullptr);
  REQUIRE(asink != nullptr);

  for (GstElement* src : {vsrc, asrc})
  {
    g_object_set(src, "format", GST_FORMAT_TIME, "is-live", TRUE,
                 "block", TRUE, "max-buffers", static_cast<guint64>(0),
                 nullptr);
  }
  // async=FALSE: preroll needs caps, and the caps only exist once the reader
  // has parsed the header -- so a sink that waits for preroll would stall the
  // pipeline in PAUSED before the first frame arrives.
  g_object_set(vsink, "sync", FALSE, "async", FALSE, nullptr);
  g_object_set(asink, "sync", FALSE, "async", FALSE, nullptr);

  gst_bin_add_many(GST_BIN(pipeline), vsrc, vsink, asrc, asink, nullptr);
  REQUIRE(gst_element_link(vsrc, vsink));
  REQUIRE(gst_element_link(asrc, asink));

  counter video_count;
  attach_probe(vsrc, &video_count);

  const std::uint16_t port = 19333;
  raw_local_input reader(vsrc, asrc, port,
                         [](const std::string& line)
                         { std::fprintf(stderr, "[raw] %s", line.c_str()); });
  // Bring the pipeline to PLAYING and let it settle BEFORE the reader pushes:
  // appsrc block=TRUE blocks the first push until the pipeline has prerolled,
  // so pushing into a not-yet-PLAYING pipeline deadlocks the reader thread.
  REQUIRE(gst_element_set_state(pipeline, GST_STATE_PLAYING)
          != GST_STATE_CHANGE_FAILURE);
  REQUIRE(gst_element_get_state(pipeline, nullptr, nullptr, 5 * GST_SECOND)
          == GST_STATE_CHANGE_SUCCESS);
  reader.start();

  // ---- The synthetic OBS client: connect, send header, then N frames ---------
  std::atomic<bool> sender_done {false};
  std::atomic<bool> send_ok {true};
  std::thread client(
      [&]
      {
        int fd = -1;
        for (int attempt = 0; attempt < 200 && fd < 0; ++attempt)
        {
          fd = ::socket(AF_INET, SOCK_STREAM, 0);
          sockaddr_in addr {};
          addr.sin_family = AF_INET;
          addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
          addr.sin_port = htons(port);
          if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr))
              != 0)
          {
            ::close(fd);
            fd = -1;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
          }
        }
        if (fd < 0)
        {
          send_ok = false;
          sender_done = true;
          return;
        }
        // Never let a stalled reader block send() forever: the test's join must
        // see this thread finish.
        timeval tv {};
        tv.tv_sec = 2;
        ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

        stream_header hdr {};
        hdr.magic = kMagic;
        hdr.version = kVersion;
        hdr.width = width;
        hdr.height = height;
        hdr.fps_num = fps;
        hdr.fps_den = 1;
        hdr.format = kObsYuy2;
        hdr.planes = 1;
        hdr.audio_rate = 0;  // video-only keeps the copy path out of this test
        if (!write_all(fd, &hdr, sizeof(hdr)))
        {
          send_ok = false;
        }

        std::vector<std::uint8_t> payload(frame_bytes, 0x80);
        const std::uint64_t period_ns = 1'000'000'000ULL / fps;
        for (std::uint32_t i = 0; i < frames && send_ok; ++i)
        {
          frame_header fh {};
          fh.timestamp = static_cast<std::uint64_t>(i) * period_ns;
          fh.kind = kKindVideo;
          fh.payload_bytes = frame_bytes;
          fh.units = 1;
          if (!write_all(fd, &fh, sizeof(fh))
              || !write_all(fd, payload.data(), payload.size()))
          {
            send_ok = false;
            break;
          }
        }
        ::shutdown(fd, SHUT_WR);
        ::close(fd);
        sender_done = true;
      });

  // Wait for the reader to drain everything, up to a generous ceiling.
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  while (!sender_done && std::chrono::steady_clock::now() < deadline)
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  client.join();
  // The reader finishes the last frames after the client closes; give it room.
  for (int i = 0; i < 100 && video_count.buffers.load() < frames; ++i)
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }

  const auto delivered = video_count.buffers.load();
  reader.stop();
  gst_element_set_state(pipeline, GST_STATE_NULL);
  gst_object_unref(pipeline);

  INFO("sent " << frames << " frames, appsrc received " << delivered);
  CHECK(send_ok.load());
  // Backpressure mode ends the stream rather than thinning it: if the reader
  // could not keep up at 60 fps, delivered < frames here, which is exactly the
  // silent 60 fps loss this test exists to catch.
  CHECK(delivered == frames);
}
