// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once
#include <atomic>
#include <cstdint>
#include <deque>
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "lib/address.h"
#include "lib/rist_bandwidth.h"
#include "stats/peer_table.h"
#include "transport/uplink.h"

class encode;
class transport;
struct ndi_input;
class user_interface;

enum class input_mode : std::uint8_t
{
  testsrc,
  mpegts,
  sdp,
  ndi,
  raw_local,  // uncompressed video+audio from the OBS raw output plugin
  // MC4: a JPEG XS camera on the LAN, ingested over the SAME path the mpegts
  // mode uses (tsparse/tsdemux -> decodebin3 -> svtjpegxsdec). Placed BEFORE
  // `none` so the existing menu user_data indices (which mirror this enum)
  // and every switch case keep their meaning -- the same rule raw_local's
  // addition followed.
  jpegxs_capture,
  none
};

enum class codec : std::uint8_t
{
  h264,
  h265,
  av1
};

enum class encoder : std::uint8_t
{
  amd,
  qsv,
  nvenc,
  software
};

struct buffer_data
{
  size_t buf_size {0};
  std::vector<uint8_t> buf_data;
};

enum class bitrate_source : std::uint8_t
{
  local,
  remote_oob
};

struct __attribute__((packed)) wan_telemetry
{
  uint8_t link_quality;
  uint32_t worst_case_rtt;  // network byte order on the wire
};
static_assert(sizeof(wan_telemetry) == 5,
              "wan_telemetry must be exactly 5 bytes");

struct cumulative_stats
{
  // Guards every member below. Held by the RIST stats thread when writing the
  // deques/aggregates and by readers (UI, scaling logic) when reading them.
  mutable std::mutex mutex;
  std::deque<int> bandwidth;
  // Cumulative packet counters, so they are 64-bit here and in their sums: the
  // samples are librist's running totals, and an int sum of them overflows
  // within about half an hour of a 20 Mbit/s stream.
  std::deque<std::uint64_t> retransmitted_packets;
  std::deque<std::uint64_t> total_packets;
  std::deque<int> encode_bitrate;
  int bandwidth_avg = 0;
  std::uint64_t retransmitted_packets_sum = 0;
  std::uint64_t total_packets_sum = 0;
  int encode_bitrate_avg = 0;
  int current_bitrate = 0;
  double previous_quality = 0.0;
  int wan_quality = 0;
  uint32_t wan_rtt = 0;
  // ABR decision window (bitrate_scale.cpp). Kept with the rest of the scaling
  // state so both entry points share one copy: the local RIST stats path and
  // the remote_oob path are mutually exclusive, but only one of them may be
  // able to move the bitrate at a time.
  int64_t last_decision_ms = 0;
  int64_t last_decrease_ms = 0;
  double window_quality_sum = 0.0;
  int window_quality_count = 0;
  // What the last decision actually did, for the dashboard's
  // "last ABR decision + reason" line (stats/decision_record.h). `leg` is the
  // identity of the sample that drove it, read for labelling only; an empty
  // leg means the source carries no peer identity (WAN telemetry).
  int decision_delta_kbps = 0;
  // The rate as it stood when this decision was recorded, so a reader cannot
  // pair a delta from one window with a current_bitrate from another.
  int decision_running_kbps = 0;
  std::string decision_trigger;
  std::string decision_leg;
  // Per-peer display state (4c): the latest sample per RIST peer identity, so
  // the panes show every bonded leg instead of whichever callback fired last.
  // Display only -- the ABR reads the sample it was handed, never this.
  peer_stats::registry peers;
};

struct input_config
{
  std::string selected_input;
  input_mode selected_input_mode = input_mode::none;
  // MC4 jpegxs_capture only. `selected_input` stays what it is for mpegts and
  // raw_local -- the LISTEN PORT -- and the camera chosen from the LAN browse
  // (k_cam_service) lives here, because a unicast reader needs both the port it
  // binds and the camera address it routes toward (and filters on). Both empty
  // is the manual fallback (DT-19): bind the wildcard and accept any sender.
  std::string capture_address;
  std::string capture_name;  // the advertised name, for the UI/logs only
  // The LISTEN PORT of the TCP ingests (mpegts, raw_local/OBS raw, jpegxs
  // capture), kept apart from `selected_input`. One field served both that port
  // and the NDI device name, so switching to NDI and back left the device name
  // sitting in the port field, where it read as a port.
  std::string listen_port;
};

struct encode_config
{
  codec selected_codec = codec::h264;
  encoder selected_encoder = encoder::software;
  std::atomic<int> bitrate {4300};
  std::atomic<bitrate_source> scaling_source {bitrate_source::local};
  // MPEG-TS packets per mux output buffer = bytes per RIST datagram (n * 188).
  // 7 (=1316 B) is the standard RTP/MPEG-TS payload, but with RIST's RTP/GRE
  // headers that can exceed a low cellular path MTU and get IP-fragmented (one
  // lost fragment drops the whole packet). Lower it (e.g. 6 => 1128 B) so each
  // RIST datagram fits under the link MTU. Applied at the next Start.
  std::atomic<int> mpegts_alignment {7};
};

struct output_config
{
  std::string address = "127.0.0.1:5000";
  std::string host = "127.0.0.1";
  int port = 5000;
  int streams = 1;
  // Recovery buffer floor must leave room for several retransmit rounds over a
  // high-RTT mobile link; reorder hold-off must be a SMALL fraction of it
  // (librist default 15 ms). A large reorder value (was 240 ms, ~= buffer_min)
  // eats the recovery window and disables retransmission.
  int buffer_min = 1000;
  int buffer_max = 5000;
  int rtt_min = 40;
  int rtt_max = 500;
  int reorder_buffer = 30;
  int bandwidth = 6000;
  // The session's RIST PSK, when the allocation issued one for the DIRECT leg.
  // A dedicated field, never a URL parameter (H2): the sender hands it to
  // librist through RISTNetSenderSettings::mPSK, which applies it to every peer
  // of the bond. Empty keeps the leg clear, which is what a bridged session
  // needs -- the encoder's hop to the bridge is a clear LAN leg by design and
  // the bridge encrypts its own WAN leg.
  std::string psk;
  // Key size the session asked for. 0 = unset. The sender only keys at AES-128
  // (see transport::setup_rist_sender); 256 is refused rather than downgraded.
  int psk_aes = 0;
  // The interfaces this host may send the bond over. Empty is the one leg this
  // encoder has always sent -- the default route, no `miface` and no `weight`
  // in the URL -- so an operator who never configured an uplink is unaffected.
  // With entries each leg is a peer on the SAME host:port, pinned to its
  // adapter (see transport/uplink.h); all of them leave by different devices.
  std::vector<uplink::config> uplinks;
};

// The uplink this host measured with the upload probe, and the destination it
// was measured against. Read-only data rather than a setting: the operator
// never types it, and a figure only applies to the destination it was taken
// over, so a changed address invalidates it.
struct upload_measurement
{
  // 0 means the probe has not produced a figure.
  int kbps = 0;
  // The rist:// address the figure was measured against.
  std::string destination;
  // ISO-8601 local time the ramp finished, empty when unmeasured.
  std::string taken_at;

  auto valid() const -> bool { return kbps > 0; }
};

// ---------------------------------------------------------------------------
// Bridge control (DT-19, DT-21). The rist2rist bridge on the customer LAN: the
// encoder finds it, claims it ONCE, then applies the configuration it should
// run. The bridge never contacts the backplane and holds no fleet credential.
//
// This is the LAN-side slice: discovery, claim and apply all work with no
// hosted backend, because a claim's token comes FROM the bridge. Where the
// token comes from is the only thing the portal changes.
// ---------------------------------------------------------------------------
struct bridge_control_config
{
  // Manual fallback (DT-19): discovery is a convenience, never a dependency, so
  // an address here is used when the browse finds nothing.
  std::string address;
  std::string bridge_uid;  // the mDNS instance, once found or claimed
  // The pair token. A SECRET: registered with the secrets registry so it cannot
  // reach a log pane, and shown in the UI only as "set"/"not set".
  std::string token;
  std::string listen_url {"rist://0.0.0.0:5000"};  // what the BRIDGE listens on
  // Interface on the BRIDGE that joins a multicast listen group, carried in the
  // listen URL as `miface=`. Empty means resolve it: the interface already in
  // the URL, then this host's route to the group, then the uplink below (see
  // bridge/join_interface.h). It names a device on the router, not on this
  // host, so there is no compile-time value for it.
  std::string listen_miface;
  std::string forward_to;  // the external ingest node it forwards to
  std::string interface_name {"wan"};  // the bridge's uplink to bond over
  // Encrypt the bridge's WAN output leg. The local listen leg stays clear:
  // the secret rides the output URL, never a global bridge setting.
  bool encrypt_wan_leg = false;
  std::string last_error;  // shown in the UI; not persisted
};

// ---------------------------------------------------------------------------
// Hosted control plane (BACKPLANE §2/§4). The encoder is self-host-only until
// this is populated: `backplane_url` + `device_token` are what let it onboard
// as a device and reach the portal at all.
//
// The device token is a SECRET (it authorises everything against the account),
// so it is registered with the secrets registry and shown in the UI only as
// set/not-set.
// ---------------------------------------------------------------------------
struct hosted_config
{
  std::string backplane_url;  // e.g. https://api.backplane.example.au
  std::string device_token;  // SECRET; from the RFC 8628 device flow
  long device_id = 0;  // the backplane's id for this encoder
  // The backplane's row for the bridge this encoder is driving. Learned from
  // the report, and needed to fetch a pair token the portal holds (DT-21 path
  // A).
  long bridge_id = 0;
};

inline std::pair<std::string, int> parse_address(const std::string& addr)
{
  // Single implementation: parse_rist_address handles the scheme, the query,
  // bracketed IPv6 and a bare IPv6 literal. Splitting on the first ':' here
  // used to read "rist://host:20000" as host "rist", port 5000 -- a destination
  // that resolves to nothing, so the sender reported packets while the wire
  // carried only keepalives.
  auto parsed = obr::parse_rist_address(addr);
  return {parsed.host, parsed.port};
}

// The system hostname, capped to a stable short label; "encoder" when the
// hostname cannot be read.
auto default_encoder_name() -> std::string;

struct library
{
  library() noexcept;
  ~library();
  library(const library&) = delete;
  library& operator=(const library&) = delete;
  library(library&&) = delete;
  library& operator=(library&&) = delete;

  std::atomic_bool is_running {false};
  std::atomic_bool preview_running {false};
  std::shared_ptr<std::atomic<bool>> run_flag;

  std::vector<std::thread> threads;
  std::thread preview_thread;

  input_config input_cfg;
  encode_config encode_cfg;
  output_config output_cfg;
  // This instance's name: the title bar, the device-flow registration and the
  // allocate request all use it so a multi-encoder account is readable.
  std::string encoder_name;
  bridge_control_config bridge_ctl;
  hosted_config hosted;
  // The aggregate WAN rate the bridge measured at its last successful
  // calibration, in kbit/s. A measurement rather than a setting: it is not
  // persisted, and 0 means no link has been measured since this launch. Written
  // by the calibration worker, read when a hosted session sizes its transcode
  // target (transcode_rate.h).
  std::atomic<int> bridge_link_budget_kbps {0};
  // The uplink the probe measured for a direct session. Persisted with the
  // destination it belongs to; rist_bandwidth_kbps() is what turns it into a
  // sender ceiling, and only for that destination.
  upload_measurement upload;

  cumulative_stats stats;

  // Accessed concurrently from the main thread (run_loop), stop(), and RIST
  // callback threads. C++20 std::atomic<shared_ptr> serialises the swap.
  std::atomic<std::shared_ptr<encode>> encoder_ptr;

  void log_append(const std::string& msg) const;
};

// ---------------------------------------------------------------------------
// Secret hygiene (FIXPLAN M1.9). Stream keys, bearer tokens and PSKs must
// never reach the UI log panes or the transport log. Register every secret as
// soon as it is known; route every log line through redact() before display.
// URLs are loggable by definition — secrets never enter URLs — but librist and
// third-party lines are redacted defensively anyway.
// ---------------------------------------------------------------------------

namespace secrets
{
// Remember a secret value so redact() can mask it. Values shorter than 4
// characters are ignored (masking them would shred normal text). Idempotent.
void register_secret(const std::string& value);

// Return text with every registered secret replaced by "***" and the values
// of secret=/streamid=/psk=/token= URL-style parameters masked.
auto redact(std::string text) -> std::string;
}  // namespace secrets

struct app_context
{
  library lib;
  user_interface* ui = nullptr;
  std::unique_ptr<transport> transporter;
  std::unique_ptr<ndi_input> ndi;
};