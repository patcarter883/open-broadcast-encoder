// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <format>
#include <vector>

#include "encode/raw_local.h"

#include <gst/app/gstappsrc.h>

#include "encode/appsrc_policy.h"
#include "encode/raw_format.h"
#include "encode/socket_compat.h"

namespace
{
// ---- The wire, mirrored from obs-raw-output/src/raw-output.c ----------------
// Keep this in lockstep with that file: it is the authoritative definition of
// an external format, so a change there must change this too.
constexpr std::uint32_t kMagic = 0x4F424352u;  // 'OBCR'
constexpr std::uint32_t kVersion = 2u;

constexpr std::uint32_t kKindVideo = 0u;
constexpr std::uint32_t kKindAudio = 1u;
constexpr std::uint32_t kAudioF32Planar = 1u;

// A wire-timestamp rewind larger than this is not the odd out-of-order packet
// the clamp is meant for; it is a source rewind or an OBS output restart that
// reset the epoch. Naming that class separately is what makes the cumulative
// drift it causes visible instead of silent (live L5).
constexpr std::uint64_t kEpochResetNs = GST_SECOND;

// How long the picture may be silent, while audio still arrives, before it is
// called a stall. Chosen under a second so the operator sees it during the
// event, above a single dropped frame at any sane rate so an ordinary hitch
// does not trip it.
constexpr auto kVideoStallThreshold = std::chrono::milliseconds(750);

constexpr std::size_t kMaxPlanes = 3;

#pragma pack(push, 1)
struct obc_stream_header
{
  std::uint32_t magic;
  std::uint32_t version;
  std::uint32_t width;
  std::uint32_t height;
  std::uint32_t fps_num;
  std::uint32_t fps_den;
  std::uint32_t format;  // OBS enum video_format
  std::uint32_t planes;
  std::uint32_t linesize[kMaxPlanes];  // always 0: unknown until frame one
  std::uint32_t plane_bytes[kMaxPlanes];
  std::uint32_t reserved;
  std::uint32_t audio_rate;  // 0 => the source has no audio
  std::uint32_t audio_channels;
  std::uint32_t audio_format;
  std::uint32_t audio_reserved[5];
};

struct obc_frame_header
{
  std::uint64_t timestamp;
  std::uint32_t kind;
  std::uint32_t payload_bytes;
  std::uint32_t units;  // video: plane count; audio: sample frames
  std::uint32_t reserved;
};
#pragma pack(pop)

static_assert(sizeof(obc_stream_header) == 92,
              "stream header must be exactly 92 bytes");
static_assert(sizeof(obc_frame_header) == 24,
              "frame header must be exactly 24 bytes");

// Polling rather than a blocking accept/recv is what lets stop() return
// promptly: the thread re-checks its stop flag every kPollTimeoutMs instead of
// parking in a syscall while another thread tries to close the descriptor out
// from under it.
constexpr int kPollTimeoutMs = 200;

// The plugin sends 3.1 MB frames at 60 fps. A deep receive buffer keeps a
// scheduling hiccup on this side from becoming a dropped frame on that side.
constexpr int kReceiveBufferBytes = 8 * 1024 * 1024;
}  // namespace

raw_local_input::raw_local_input(
    GstElement* video_src,
    GstElement* audio_src,
    std::uint16_t port,
    std::function<void(const std::string&)> log_func,
    format_verdict_fn format_verdict,
    std::function<void(const std::string&)> status_func,
    push_mode mode)
    : video_src {video_src}
    , audio_src {audio_src}
    , port {port}
    , log_func {std::move(log_func)}
    , format_verdict_slot {std::move(format_verdict)}
    , status_func {std::move(status_func)}
    , mode {mode}
{
}

raw_local_input::~raw_local_input()
{
  this->stop();
}

void raw_local_input::start()
{
  if (this->reader.joinable()) {
    return;
  }
  this->stop_requested.store(false);
  this->reader = std::thread([this] { this->run(); });
}

void raw_local_input::stop()
{
  this->stop_requested.store(true);
  if (this->reader.joinable()) {
    this->reader.join();
  }
}

void raw_local_input::log(const std::string& msg) const
{
  if (this->log_func) {
    this->log_func(msg);
  }
}

void raw_local_input::status(const std::string& msg) const
{
  if (this->status_func) {
    this->status_func(msg);
  }
}

auto raw_local_input::open_listener() -> bool
{
  obc_socket::start_up();
  const obc_socket::handle fd = ::socket(AF_INET, SOCK_STREAM, 0);
  if (fd == obc_socket::invalid_handle) {
    log(std::format("[raw] socket() failed: {}\n", obc_socket::last_error()));
    return false;
  }

  int on = 1;
  ::setsockopt(fd,
               SOL_SOCKET,
               SO_REUSEADDR,
               reinterpret_cast<const char*>(&on),
               sizeof(on));
  int rcvbuf = kReceiveBufferBytes;
  ::setsockopt(fd,
               SOL_SOCKET,
               SO_RCVBUF,
               reinterpret_cast<const char*>(&rcvbuf),
               sizeof(rcvbuf));

  sockaddr_in addr {};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  addr.sin_port = htons(this->port);

  if (::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
    log(std::format("[raw] bind to port {} failed: {}\n",
                    this->port,
                    obc_socket::last_error()));
    obc_socket::close_handle(fd);
    return false;
  }
  if (::listen(fd, 1) != 0) {
    log(std::format("[raw] listen failed: {}\n", obc_socket::last_error()));
    obc_socket::close_handle(fd);
    return false;
  }

  this->listen_fd.store(fd);
  this->status(std::format(
      "listening on port {} - waiting for the OBS raw output", this->port));
  log(
      std::format("[raw] listening on port {} for the OBS raw output "
                  "(set OBC_RAW_TARGET=127.0.0.1:{})\n",
                  this->port,
                  this->port));
  return true;
}

auto raw_local_input::accept_connection() -> obc_socket::handle
{
  const obc_socket::handle fd = this->listen_fd.load();
  if (fd == obc_socket::invalid_handle) {
    return obc_socket::invalid_handle;
  }

  obc_socket::poll_descriptor pfd {};
  pfd.fd = fd;
  pfd.events = POLLIN;
  if (obc_socket::poll(&pfd, 1, kPollTimeoutMs) <= 0) {
    return obc_socket::invalid_handle;  // timeout, or interrupted: re-check the
                                        // flag
  }
  return ::accept(fd, nullptr, nullptr);
}

auto raw_local_input::read_exact(obc_socket::handle fd,
                                 void* buf,
                                 std::size_t len) -> bool
{
  auto* out = static_cast<std::uint8_t*>(buf);
  std::size_t got = 0;
  while (got < len) {
    if (this->stop_requested.load()) {
      return false;
    }

    obc_socket::poll_descriptor pfd {};
    pfd.fd = fd;
    pfd.events = POLLIN;
    const int ready = obc_socket::poll(&pfd, 1, kPollTimeoutMs);
    if (ready < 0) {
      if (obc_socket::interrupted()) {
        continue;
      }
      return false;
    }
    if (ready == 0) {
      continue;
    }

    const auto n = ::recv(
        fd, reinterpret_cast<char*>(out + got), static_cast<int>(len - got), 0);
    if (n == 0) {
      return false;  // peer closed
    }
    if (n < 0) {
      if (obc_socket::interrupted()) {
        continue;
      }
      return false;
    }
    got += static_cast<std::size_t>(n);
  }
  return true;
}

auto raw_local_input::read_stream_header(obc_socket::handle fd) -> bool
{
  obc_stream_header hdr {};
  if (!this->read_exact(fd, &hdr, sizeof(hdr))) {
    log("[raw] no stream header (closed before any data arrived)\n");
    return false;
  }
  if (hdr.magic != kMagic) {
    log(std::format("[raw] bad magic 0x{:08X}: not an OBS raw output\n",
                    hdr.magic));
    return false;
  }
  if (hdr.version != kVersion) {
    log(
        std::format("[raw] wire version {} but this build speaks {}; rebuild "
                    "the plugin or update raw_local_input\n",
                    hdr.version,
                    kVersion));
    return false;
  }

  const char* const fmt = obs_video_format_to_gst(hdr.format);
  if (fmt == nullptr) {
    log(std::format("[raw] unsupported OBS video_format {}: cannot set caps\n",
                    hdr.format));
    return false;
  }
  // The format decides which codecs and destinations can carry this stream, and
  // that policy belongs to the encoder that owns this reader. Ask before a
  // single frame is pushed: a refusal is reported here and the connection
  // dropped, so a corrected OBS reconnects into the same session.
  if (this->format_verdict_slot) {
    const std::string refusal = this->format_verdict_slot(hdr.format);
    if (!refusal.empty()) {
      log(std::format("[raw] refusing the stream: {}\n", refusal));
      return false;
    }
  }
  if (hdr.fps_num == 0 || hdr.fps_den == 0) {
    log("[raw] stream header has a zero frame rate\n");
    return false;
  }

  if (this->base_set
      && (hdr.width != this->width || hdr.height != this->height)) {
    // A mid-session geometry change is legal to announce but most encoders
    // cannot renegotiate in place, so say so rather than debug it later.
    log(
        std::format("[raw] warning: geometry changed {}x{} -> {}x{}; the "
                    "encoder may not follow a mid-stream change\n",
                    this->width,
                    this->height,
                    hdr.width,
                    hdr.height));
  }

  this->width = hdr.width;
  this->height = hdr.height;
  this->fps_num = hdr.fps_num;
  this->fps_den = hdr.fps_den;

  // No colorimetry is set here. OBS's colour space does not travel on the wire,
  // and every encoder in this pipeline ignores a raw `colorimetry` field:
  // measured, vah265enc writes no VUI and exposes no colour property at all, so
  // a bt709 capture decodes as "unknown" at the far end either way (see
  // DECISIONS.md DT-17 before adding a field here and expecting it to reach the
  // bitstream). The stream is 4:2:0 SDR, which platforms read as BT.709 by
  // convention.
  GstCaps* vcaps = gst_caps_new_simple("video/x-raw",
                                       "format",
                                       G_TYPE_STRING,
                                       fmt,
                                       "width",
                                       G_TYPE_INT,
                                       static_cast<int>(hdr.width),
                                       "height",
                                       G_TYPE_INT,
                                       static_cast<int>(hdr.height),
                                       "framerate",
                                       GST_TYPE_FRACTION,
                                       static_cast<int>(hdr.fps_num),
                                       static_cast<int>(hdr.fps_den),
                                       nullptr);
  gst_app_src_set_caps(GST_APP_SRC(this->video_src), vcaps);
  gst_caps_unref(vcaps);

  // A preview queue is a COUNT of frames of this stream's real size, so its
  // byte cap follows the caps: one fixed byte count is the right depth at
  // exactly one resolution and too shallow above it, and a queue that fills
  // early drops frames the operator was watching. The element still never
  // blocks (block=false, leaky-type=downstream in the pipeline), so this only
  // changes how deep the queue is -- dropping a preview frame stays preferable
  // to stalling the ingest.
  if (this->mode == push_mode::drop) {
    const std::uint64_t preview_max_bytes =
        appsrc_policy::preview_video_max_bytes(fmt, hdr.width, hdr.height);
    g_object_set(this->video_src,
                 "max-bytes",
                 static_cast<guint64>(preview_max_bytes),
                 nullptr);
  }

  this->audio_present = hdr.audio_rate > 0 && hdr.audio_channels > 0
      && hdr.audio_format == kAudioF32Planar;
  if (this->audio_present) {
    this->audio_rate = hdr.audio_rate;
    this->audio_channels = hdr.audio_channels;
    // Interleaved, not the channel-planar layout the wire uses: audioconvert
    // needs a GstAudioMeta to consume a non-interleaved appsrc buffer and
    // asserts in gst_audio_buffer_map without one. read_planar_as_interleaved()
    // repacks each chunk before it is pushed.
    GstCaps* acaps = gst_caps_new_simple("audio/x-raw",
                                         "format",
                                         G_TYPE_STRING,
                                         "F32LE",
                                         "layout",
                                         G_TYPE_STRING,
                                         "interleaved",
                                         "rate",
                                         G_TYPE_INT,
                                         static_cast<int>(hdr.audio_rate),
                                         "channels",
                                         G_TYPE_INT,
                                         static_cast<int>(hdr.audio_channels),
                                         nullptr);
    gst_app_src_set_caps(GST_APP_SRC(this->audio_src), acaps);
    gst_caps_unref(acaps);
  } else if (hdr.audio_rate > 0) {
    log(
        std::format("[raw] audio announced in an unknown format {}; sending "
                    "video only\n",
                    hdr.audio_format));
  }

  const std::string audio_desc = this->audio_present
      ? std::format(
          "{} Hz {} ch float32 planar", this->audio_rate, this->audio_channels)
      : std::string("none");

  log(
      std::format("[raw] OBS stream: {}x{} @ {}/{} {} ({} plane(s)); audio "
                  "{}\n",
                  hdr.width,
                  hdr.height,
                  hdr.fps_num,
                  hdr.fps_den,
                  fmt,
                  hdr.planes,
                  audio_desc));
  return true;
}

void raw_local_input::frame_loop(obc_socket::handle fd)
{
  while (!this->stop_requested.load()) {
    if (!this->read_and_push(fd)) {
      break;
    }
  }
}

auto raw_local_input::read_and_push(obc_socket::handle fd) -> bool
{
  obc_frame_header fh {};
  if (!this->read_exact(fd, &fh, sizeof(fh))) {
    return false;
  }
  if (fh.payload_bytes == 0) {
    log("[raw] frame header carries an empty payload; dropping the stream\n");
    return false;
  }

  const bool is_video = fh.kind == kKindVideo;
  const bool is_audio = fh.kind == kKindAudio;
  if (!is_video && !is_audio) {
    log(std::format("[raw] unknown frame kind {}; dropping the stream\n",
                    fh.kind));
    return false;
  }

  if (is_audio && !this->audio_present) {
    // Audio we were never told how to interpret. Consume the payload anyway so
    // the reader stays aligned with the byte stream.
    std::vector<std::uint8_t> scratch(fh.payload_bytes);
    return this->read_exact(fd, scratch.data(), scratch.size());
  }

  GstBuffer* const buf =
      gst_buffer_new_allocate(nullptr, fh.payload_bytes, nullptr);
  if (buf == nullptr) {
    log("[raw] failed to allocate a frame buffer\n");
    return false;
  }

  GstMapInfo map {};
  if (!gst_buffer_map(buf, &map, GST_MAP_WRITE)) {
    gst_buffer_unref(buf);
    log("[raw] failed to map a frame buffer for writing\n");
    return false;
  }
  const bool read_ok = is_video
      ? this->read_exact(fd, map.data, fh.payload_bytes)
      : this->read_planar_as_interleaved(fd, map.data, fh.payload_bytes);
  gst_buffer_unmap(buf, &map);
  if (!read_ok) {
    gst_buffer_unref(buf);
    return false;
  }

  // Both streams are measured from the one base, so the offset between them
  // survives: this is the sync, and nothing here may re-derive it per stream.
  const std::uint64_t wire_pts = this->running_pts(fh.timestamp);
  const std::uint64_t duration = is_video
      ? gst_util_uint64_scale(GST_SECOND * this->fps_den, 1, this->fps_num)
      : gst_util_uint64_scale(GST_SECOND, fh.units, this->audio_rate);
  GST_BUFFER_DURATION(buf) = duration;

  // Watch the WIRE timestamp for the two shapes that reach here silently: a
  // source handing back a rewind (any scene source, not just the JXS one), and
  // an OBS output restart that resets the timestamp epoch. The monotonic clamp
  // below absorbs both -- and in doing so quietly compresses the outgoing
  // timeline against real time if the epoch moved, which over a two-hour
  // stream is cumulative drift. Counting it here is what turns that from an
  // invisible clamp into a reported condition (recorder D2/D5, live L4/L5).
  //
  // Per stream: the two are stamped from OBS's one clock but advance on
  // separate accumulators -- video by the frame interval, audio by samples over
  // the sample rate -- so they interleave with a small offset that comes and
  // goes. A single shared high-water mark reads that offset as a rewind on
  // nearly every chunk of whichever stream is momentarily behind. The OBS
  // plugin counts per stream for the same reason.
  std::uint64_t& last_wire =
      is_video ? this->last_video_wire_ts : this->last_audio_wire_ts;
  bool& wire_seen =
      is_video ? this->video_wire_ts_set : this->audio_wire_ts_set;
  if (wire_seen) {
    if (fh.timestamp < last_wire) {
      this->ts_rewinds++;
      if (fh.timestamp + kEpochResetNs < last_wire) {
        this->ts_epochs++;
        log(std::format(
            "[raw] wire timestamp jumped back {:.3f}s on {} -- source rewind "
            "or OBS output restart; re-basing would be needed to keep real time "
            "(epoch resets: {})\n",
            static_cast<double>(last_wire - fh.timestamp)
                / static_cast<double>(GST_SECOND),
            is_video ? "video" : "audio",
            this->ts_epochs));
      }
    }
    last_wire = fh.timestamp;
  } else {
    wire_seen = true;
    last_wire = fh.timestamp;
  }

  // Advance monotonically, one timeline per stream. A wire timestamp behind the
  // running one keeps the previous step instead of repeating it: mpegtsmux
  // discards buffers whose DTS does not advance, which starves the mux on the
  // audio pad and stalls the whole encode.
  std::uint64_t pts = wire_pts;
  std::uint64_t& last = is_video ? this->last_video_pts : this->last_audio_pts;
  bool& seen = is_video ? this->video_pts_set : this->audio_pts_set;
  if (seen && pts <= last) {
    pts = last + duration;
    this->ts_clamped++;
  }
  last = pts;
  seen = true;
  GST_BUFFER_PTS(buf) = pts;

  if (is_video) {
    this->video_frames++;
  } else {
    this->audio_chunks++;
  }

  // The preview pushes through its own path: it may drop a frame, the encode
  // path may not, and that difference is the whole reason the two policies
  // exist. push_buffer takes ownership of the buffer, including on failure.
  GstElement* const src = is_video ? this->video_src : this->audio_src;
  if (this->mode == push_mode::drop) {
    this->push_preview(src, buf, fh.payload_bytes);
  } else {
    const GstFlowReturn ret = gst_app_src_push_buffer(GST_APP_SRC(src), buf);
    if (ret != GST_FLOW_OK) {
      log(std::format("[raw] appsrc push failed: {}\n",
                      gst_flow_get_name(ret)));
      return false;
    }
  }

  // Video-stall detection (live L10): the mux will keep emitting audio-only if
  // the picture stops, so far downstream no one sees the picture has gone. It
  // is visible here as audio still arriving while no video frame has for
  // kVideoStallThreshold. Report the transition (once) and the return, rather
  // than every frame, so the operator gets one clear line per stall.
  const auto now_frame = std::chrono::steady_clock::now();
  if (is_video) {
    this->last_video_frame = now_frame;
    this->video_seen = true;
    if (this->stall_reported) {
      this->stall_reported = false;
      this->status("video restored");
      log("[raw] video frames are arriving again\n");
    }
  } else if (this->video_seen && !this->stall_reported &&
             now_frame - this->last_video_frame >= kVideoStallThreshold) {
    this->stall_reported = true;
    this->last_stall_report = now_frame;
    const auto stalled_for = std::chrono::duration_cast<std::chrono::milliseconds>(
        now_frame - this->last_video_frame);
    this->status(std::format(
        "VIDEO STALLED - no picture for {:.1f}s while audio continues",
        static_cast<double>(stalled_for.count()) / 1000.0));
    log(std::format(
        "[raw] video stalled: no video frame for {:.1f}s while audio is still "
        "arriving; mpegtsmux keeps emitting audio-only, so the picture is "
        "frozen on the receiver with no fault downstream\n",
        static_cast<double>(stalled_for.count()) / 1000.0));
  }

  const std::uint64_t total = this->video_frames + this->audio_chunks;
  if (total % 600 == 0) {
    this->status(std::format("OBS connected - {} video frames, {} audio chunks",
                             this->video_frames,
                             this->audio_chunks));
    log(std::format("[raw] {} video frames, {} audio chunks ingesting\n",
                    this->video_frames,
                    this->audio_chunks));
  }

  // A timestamp fault that is only counted is still invisible; name it the
  // moment it happens, rate-limited so a permanently re-basing source costs one
  // line a second rather than one per frame (live L4). Clamps are expected in
  // normal operation (audio starting before the first video frame) and are not
  // logged; the rewinds and epoch resets are the ones worth an operator's eye.
  if (this->ts_rewinds != this->ts_rewinds_reported) {
    const auto now = std::chrono::steady_clock::now();
    if (now - this->last_ts_report >= std::chrono::seconds(1)) {
      this->last_ts_report = now;
      this->ts_rewinds_reported = this->ts_rewinds;
      this->status(std::format(
          "OBS connected - {} ts rewinds, {} epoch resets, {} clamped",
          this->ts_rewinds,
          this->ts_epochs,
          this->ts_clamped));
      log(std::format(
          "[raw] timestamp guard: {} rewind(s), {} epoch reset(s), {} clamped "
          "so far\n",
          this->ts_rewinds,
          this->ts_epochs,
          this->ts_clamped));
    }
  }
  return true;
}

// The preview must never park this reader. A push that blocks stops the socket
// being drained, and OBS gives up on a peer that stops reading -- so a stalled
// preview window would take the live ingest down with it. The element is
// block=false and leaky, so a full queue would drop the frame inside the
// element; checking the level first makes the drop happen here, where it can be
// counted and reported, and keeps push_buffer from being called at all.
void raw_local_input::push_preview(GstElement* src,
                                   GstBuffer* buf,
                                   std::uint32_t payload_bytes)
{
  guint64 level = 0;
  guint64 max_bytes = 0;
  g_object_get(
      src, "current-level-bytes", &level, "max-bytes", &max_bytes, nullptr);
  if (!appsrc_policy::preview_accepts(level, payload_bytes, max_bytes)) {
    gst_buffer_unref(buf);
    this->note_preview_drop();
    return;
  }
  // Takes ownership of the buffer either way.
  if (gst_app_src_push_buffer(GST_APP_SRC(src), buf) != GST_FLOW_OK) {
    this->note_preview_drop();
  }
}

// A stalled preview drops every frame, so the line is rate-limited to one a
// second with the count since the previous one: the operator learns the preview
// is behind without the log becoming the stall.
void raw_local_input::note_preview_drop()
{
  this->dropped_frames++;
  this->dropped_since_log++;
  const auto now = std::chrono::steady_clock::now();
  const bool first = this->last_drop_log.time_since_epoch().count() == 0;
  if (!first && now - this->last_drop_log < std::chrono::seconds(1)) {
    return;
  }
  this->last_drop_log = now;
  this->log(std::format(
      "[raw] preview queue full: dropped {} frame(s), {} in total\n",
      this->dropped_since_log,
      this->dropped_frames));
  this->dropped_since_log = 0;
}

// Wire audio is channel-planar: channel 0's samples, then channel 1's, and so
// on. GStreamer's audioconvert will not take that from an appsrc -- a plain
// buffer carries no GstAudioMeta, so gst_audio_buffer_map asserts and the
// branch dies with "The stream is in the wrong format" -- so repack to
// interleaved.
auto raw_local_input::read_planar_as_interleaved(obc_socket::handle fd,
                                                 std::uint8_t* dst,
                                                 std::uint32_t payload_bytes)
    -> bool
{
  const std::size_t channels = this->audio_channels;
  if (channels == 0 || (payload_bytes % (channels * 4u)) != 0) {
    log(
        std::format("[raw] audio payload of {} bytes does not split into {} "
                    "channel(s); dropping the stream\n",
                    payload_bytes,
                    channels));
    return false;
  }

  std::vector<std::uint8_t> planar(payload_bytes);
  if (!this->read_exact(fd, planar.data(), planar.size())) {
    return false;
  }

  const std::size_t frames = payload_bytes / (channels * 4u);
  const auto* in = reinterpret_cast<const float*>(planar.data());
  auto* out = reinterpret_cast<float*>(dst);
  for (std::size_t frame = 0; frame < frames; ++frame) {
    for (std::size_t channel = 0; channel < channels; ++channel) {
      out[(frame * channels) + channel] = in[(channel * frames) + frame];
    }
  }
  return true;
}

auto raw_local_input::running_pts(std::uint64_t timestamp) -> std::uint64_t
{
  if (!this->base_set) {
    this->base_timestamp = timestamp;
    this->base_set = true;
  }
  // Audio can start marginally before the first video frame (a chunk's
  // timestamp is its first sample), so clamp rather than wrap.
  return (timestamp > this->base_timestamp) ? (timestamp - this->base_timestamp)
                                            : 0;
}

void raw_local_input::run()
{
  if (!this->open_listener()) {
    return;
  }

  // Preview and encode both consume frames, so "frames should be flowing" is
  // exactly this listener's lifetime. The plugin is told at both edges, and a
  // plugin that connects late is told the current state on accept.
  const std::uint16_t control_port = raw_local::control_port(this->port);
  if (control_port != 0) {
    this->control = std::make_unique<raw_control_server>(
        control_port, [this](const std::string& msg) { this->log(msg); });
    this->control->start();
    this->control->set_streaming(true);
  }

  while (!this->stop_requested.load()) {
    const obc_socket::handle fd = this->accept_connection();
    if (fd < 0) {
      continue;
    }

    this->status("OBS raw output connected - receiving");
    log("[raw] OBS raw output connected\n");
    if (this->read_stream_header(fd)) {
      this->frame_loop(fd);
    }
    obc_socket::close_handle(fd);

    // No EOS: OBS's plugin retries every couple of seconds, so the pipeline
    // stays up and a restarted OBS resumes into the same session.
    this->status(std::format(
        "OBS disconnected after {} frames - waiting for it to reconnect",
        this->video_frames));
    log(
        std::format("[raw] OBS raw output disconnected after {} video frames "
                    "and {} audio chunks; waiting for it to reconnect\n",
                    this->video_frames,
                    this->audio_chunks));
  }

  // The plugin stops before the frame listener goes: its output is sending into
  // this socket, and an explicit stop is what keeps OBS from blasting frames at
  // a port that is about to disappear.
  if (this->control) {
    this->control->set_streaming(false);
    this->control->stop();
    this->control.reset();
  }

  const obc_socket::handle fd =
      this->listen_fd.exchange(obc_socket::invalid_handle);
  if (fd != obc_socket::invalid_handle) {
    obc_socket::close_handle(fd);
  }
}
