// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#  include <windows.h>
#  include <winsock2.h>
#else
#  include <arpa/inet.h>
#  include <unistd.h>
#endif
#include <atomic>

#include <gst/gst.h>
#include <gst/video/video.h>
#include <nlohmann/json.hpp>

#include "backplane/backplane.h"
#include "backplane/device_auth.h"
#include "backplane/link_samples.h"
#include "bridge/actuate.h"
#include "bridge/bridge_client.h"
#include "bridge/bridge_token_store.h"
#include "bridge/discovery.h"
#include "bridge/join_interface.h"
#include "bridge/mdns.h"
#include "bridge/reporting.h"
#include "bridge/ubus.h"
#include "calibrate/bond_calibration_guard.h"
#include "calibrate/leg_calibration.h"
#include "calibrate/probe_lifecycle.h"
#include "calibrate/probe_policy.h"
#include "calibrate/rist_probe.h"
#include "control/control.h"
#include "core/commands.h"
#include "core/config_patch_json.h"
#include "core/session.h"
#include "core/session_probe.h"
#include "core/status_collect.h"
#include "encode.h"
#include "encode/appsrc_policy.h"
#include "lib.h"
#include "ndi_input.h"
#include "ndi_runtime.h"
#include "net/adapters.h"
#include "raw_local.h"
#include "raw_local_port.h"
#include "settings/settings.h"
#include "stats.h"
#include "transport.h"
#include "transport/librist_log_filter.h"
#include "ui/end_session_flow.h"
#include "ui_factory.h"
#include "version.h"

app_context ctx;

static bool current_session_is_bridged();

namespace
{
// The machine's own name, so several encoders of the same build stay
// distinguishable in the portal. Empty on failure: an unnamed box must not
// present a made-up one.
std::string machine_hostname()
{
  char buf[256] {};
  if (::gethostname(buf, sizeof(buf) - 1) != 0) {
    return {};
  }
  buf[sizeof(buf) - 1] = '\0';
  return std::string {buf};
}

// Written only by the signal handler, which may touch nothing but a
// sig_atomic_t. The timer below reads it on the UI thread and closes the
// window, so a signal takes the normal shutdown path and the settings still get
// saved.
volatile std::sig_atomic_t g_stop_requested = 0;

void request_stop(int)
{
  g_stop_requested = 1;
}

// The adapters a leg can be added over, as plain data the UI owns a copy of.
std::vector<ui_adapter> g_adapter_roster;

auto adapter_roster() -> std::vector<ui_adapter>
{
  std::vector<ui_adapter> roster;
  for (const net::adapter& adapter : net::list()) {
    roster.push_back({adapter.name, adapter.ipv4});
  }
  return roster;
}

auto same_roster(const std::vector<ui_adapter>& one,
                 const std::vector<ui_adapter>& other) -> bool
{
  if (one.size() != other.size()) {
    return false;
  }
  for (std::size_t i = 0; i < one.size(); ++i) {
    if (one[i].name != other[i].name || one[i].ipv4 != other[i].ipv4) {
      return false;
    }
  }
  return true;
}

// Reads the adapter set each tick and posts it only when it has changed.
void refresh_adapter_roster()
{
  if (ctx.ui == nullptr) {
    return;
  }
  std::vector<ui_adapter> next = adapter_roster();
  if (same_roster(next, g_adapter_roster)) {
    return;
  }
  g_adapter_roster = std::move(next);
  ctx.ui->set_adapter_roster(g_adapter_roster);
}

void poll_stop_requested()
{
  if (g_stop_requested != 0) {
    ctx.ui->request_close();
    return;  // hiding the main window ends the run loop, so stop polling
  }
  if (ctx.ui != nullptr) {
    const bool bridged = current_session_is_bridged();
    ctx.ui->set_uplinks_allowed(
        !bridged,
        "Bonding belongs to the router: a bridged session sends one link from "
        "this encoder.");
    refresh_adapter_roster();
  }
}
}  // namespace

// Receiver-control POSTs run on background threads so the FLTK UI never blocks
// on network I/O. They are tracked (not detached) so they can be joined at
// shutdown before ctx.ui / the FLTK ui are destroyed — a detached worker must
// never call back into transport_log()/ctx.ui after the event loop has gone.
static std::mutex control_threads_mutex;
static std::vector<std::thread> control_threads;

static void track_control_thread(std::thread t)
{
  std::lock_guard<std::mutex> guard(control_threads_mutex);
  control_threads.push_back(std::move(t));
}

static void join_control_threads()
{
  std::vector<std::thread> local;
  {
    std::lock_guard<std::mutex> guard(control_threads_mutex);
    local.swap(control_threads);
  }
  for (auto& t : local) {
    if (t.joinable()) {
      t.join();
    }
  }
}

// Link telemetry to the backplane. The reporter is built at Start, because the
// base URL and the session it reports for are both read then, and released when
// the sender stops. Guarded because the RIST stats callback runs on librist's
// thread while Start/Stop run on the UI thread.
static std::mutex link_samples_mutex;
static std::shared_ptr<backplane::link_sample_reporter> g_link_samples;
// Only the transition into and out of failure is logged: a sample is sent every
// second, and a backplane that is down for an hour must not fill the pane.
static std::atomic<bool> g_link_samples_failing {false};
// librist calls the stats callback once per PEER per interval, so a bonded
// session would otherwise emit one sample per leg.
constexpr std::int64_t k_link_sample_gap_ms = 900;

static auto encode_log(const std::string& msg)
{
  if (ctx.ui != nullptr) {
    ctx.ui->encode_log_append(msg);
  }
}

// The input reader's state for the UI's input-status line. Same discipline as
// encode_log: the reader calls this from its own thread, so it only forwards --
// the UI takes the FLTK lock for the widget write itself.
static auto input_status(const std::string& msg)
{
  if (ctx.ui != nullptr) {
    ctx.ui->set_input_status(msg);
  }
}

static auto transport_log(const std::string& msg)
{
  if (ctx.ui != nullptr) {
    ctx.ui->transport_log_append(msg);
  }
}

static void refresh_ndi_devices()
{
  if (ctx.ui != nullptr && ctx.ndi != nullptr) {
    ctx.ui->clear_ndi_choices();
    ctx.ui->add_ndi_choices(ctx.ndi->refresh_devices());
  }
}

// ---- measured uplink -------------------------------------------------------
// The probe writes ctx.lib.upload from its worker while the UI thread reads it
// to size a session and to render the pane, so the measurement is copied in and
// out under one lock.
static std::mutex upload_mutex;

static auto upload_measurement_now() -> upload_measurement
{
  std::lock_guard<std::mutex> guard(upload_mutex);
  return ctx.lib.upload;
}

// settings::save() rewrites the whole file, and the probe worker reaches it as
// well as the UI. Both locks are taken so a save never reads the measurement
// while a ramp is writing it.
static std::mutex settings_save_mtx;

static auto save_settings_to_disk() -> bool
{
  std::lock_guard<std::mutex> upload_guard(upload_mutex);
  std::lock_guard<std::mutex> save_guard(settings_save_mtx);
  return settings::save(ctx.lib);
}

// "2026-11-13 14:32", local time. The operator reads this to know whether the
// figure still describes the venue's link.
static auto fill_local_time(std::tm& out, std::time_t now) -> bool
{
#if defined(_WIN32)
  return localtime_s(&out, &now) == 0;
#else
  return ::localtime_r(&now, &out) != nullptr;
#endif
}

static auto local_timestamp_now() -> std::string
{
  const std::time_t now = std::time(nullptr);
  std::tm local {};
  if (!fill_local_time(local, now)) {
    return {};
  }
  char stamp[32] {};
  if (std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M", &local) == 0) {
    return {};
  }
  return stamp;
}

// The measured uplink that may size THIS session: a direct session, and only
// against the address it was measured to. Nullopt means nothing is known and
// the sender keeps the payload-plus-headroom ceiling.
static auto sizing_upload_kbps(bool bridged) -> std::optional<int>
{
  if (bridged) {
    return std::nullopt;
  }
  const upload_measurement measured = upload_measurement_now();
  return measured_upload_kbps_for(
      measured.kbps, measured.destination, ctx.lib.output_cfg.address);
}

// The read-only pane: the figure with when it was taken, or why there is none
// for this destination.
static void refresh_upload_display()
{
  if (ctx.ui == nullptr) {
    return;
  }
  const upload_measurement measured = upload_measurement_now();
  if (!measured.valid()) {
    ctx.ui->set_upload_calibration("uplink not measured", false);
    return;
  }
  if (measured.destination != ctx.lib.output_cfg.address) {
    // The figure describes the path to another address; it is kept, and not
    // used, until a probe covers this one.
    ctx.ui->set_upload_calibration(
        "not measured for this address - press Calibrate upload", false);
    return;
  }
  ctx.ui->set_upload_calibration(
      std::format("{} kbps, measured {}", measured.kbps, measured.taken_at),
      false);
}

// The destination field fires on every edit, so this only updates what is
// shown: a figure for the old address stops being used the moment the address
// differs, and the operator is told a probe is needed for the new one.
static void upload_destination_changed()
{
  refresh_upload_display();
}

// One ramp at a time, on its own thread: the ramp drives the transporter, so
// every path that closes the session or replaces that sender cancels and joins
// it first (calibrate/probe_lifecycle.h holds the ordering).
static probe_lifecycle::worker g_probe;

// Aborts an in-flight ramp and waits for it. A caller must not hold the FLTK
// lock: the ramp reports through setters that take it, so a join under the lock
// would wait on the thread it is joining.
static void stop_upload_probe()
{
  g_probe.stop();
}

// Measure this host's uplink to the configured destination. The ramp runs for
// seconds and drives the live RIST sender, so it is a worker like every other
// control action -- and the sender is rebuilt on that worker, never on the UI
// thread.
static void calibrate_upload()
{
  if (ctx.ui == nullptr) {
    return;
  }
  if (ctx.lib.is_running.load(std::memory_order_acquire)) {
    // The button is disabled while streaming; a queued press must not slip past
    // the rule and rebuild the sender under a live stream.
    ctx.ui->set_upload_calibration(
        "stop the stream before measuring the uplink", true);
    return;
  }
  const std::string destination = ctx.lib.output_cfg.address;
  const int encode_kbps =
      ctx.lib.encode_cfg.bitrate.load(std::memory_order_relaxed);
  if (destination.empty()) {
    ctx.ui->set_upload_calibration("set a RIST address first", true);
    return;
  }
  if (encode_kbps <= 0) {
    ctx.ui->set_upload_calibration("set an encode bitrate first", true);
    return;
  }
  if (g_probe.running()) {
    ctx.ui->set_upload_calibration("already measuring", false);
    return;
  }
  // A finished ramp still holds a joinable handle; reclaim it before starting
  // the next one.
  stop_upload_probe();
  if (ctx.transporter == nullptr) {
    ctx.transporter = std::make_unique<transport>();
  }
  const bool started = g_probe.start(
      [destination, encode_kbps]
      {
        // initSender builds a fresh context, so any sender left from a previous
        // Start is destroyed first. Both rist_destroy() and initSender() block
        // on their own threads: this one is a worker, not the UI thread.
        output_config probe_cfg = ctx.lib.output_cfg;
        probe_cfg.bandwidth = calibrate::probe_bandwidth_kbps(encode_kbps);
        ctx.transporter->destroy_sender();
        if (!ctx.transporter->setup_rist_sender(probe_cfg)) {
          transport_log("Uplink probe: the sender would not build for "
                        + destination + ". See the transport log.\n");
          ctx.ui->set_upload_calibration(
              "probe refused - see the transport log", true);
          return;
        }
        const upload_probe::hooks hooks {
            .keep_running =
                []
            {
              return !g_probe.cancel_requested()
                  && !ctx.lib.is_running.load(std::memory_order_acquire);
            },
        };
        const upload_probe::outcome outcome =
            calibrate::run_probe(*ctx.transporter, encode_kbps, hooks);
        // The probe's sender is not the session's: it is torn down here, before
        // Start builds the one the stream uses.
        ctx.transporter->destroy_sender();

        if (outcome.ok) {
          const upload_measurement measured {
              outcome.upload_kbps, destination, local_timestamp_now()};
          {
            std::lock_guard<std::mutex> guard(upload_mutex);
            ctx.lib.upload = measured;
          }
          // Saved straight away: the operator may calibrate and then quit.
          save_settings_to_disk();
          const std::string text = calibrate::format_outcome(outcome);
          transport_log("Uplink probe: " + text + " to " + destination + ", at "
                        + measured.taken_at + ".\n");
          ctx.ui->set_upload_calibration(std::format("{} kbps, measured {}",
                                                     outcome.upload_kbps,
                                                     measured.taken_at),
                                         false);
          return;
        }
        const std::string text = calibrate::format_outcome(outcome);
        transport_log("Uplink probe: " + text + " (to " + destination + ").\n");
        ctx.ui->set_upload_calibration(text, true);
      });
  if (!started) {
    // A ramp that was already in flight owns the transporter; the press is not
    // queued behind it.
    ctx.ui->set_upload_calibration("already measuring", false);
    return;
  }
  ctx.ui->set_upload_calibration("measuring - the ramp runs for a few seconds",
                                 false);
  transport_log("Uplink probe: ramping the sender to " + destination
                + " from the " + std::to_string(encode_kbps)
                + " kbps encode rate.\n");
}

// Why a per-leg run may not start: the guard is pure and shared with the tests.
namespace
{
// The weights are config: they land on the UI thread, never on the worker.
struct bond_measure_post
{
  std::vector<leg_calibration::leg_measure> legs;
};

auto measured_weight(const std::vector<uplink::config>& uplinks,
                     const std::string& name) -> int
{
  for (const uplink::config& u : uplinks) {
    if (u.name == name) {
      return u.fixed_weight;
    }
  }
  return 0;
}

void bond_measure_apply(const bond_measure_post& post)
{
  if (ctx.ui == nullptr) {
    return;
  }
  const bool applied =
      leg_calibration::apply(ctx.lib.output_cfg.uplinks, post.legs);
  if (applied) {
    save_settings_to_disk();
  }
  for (const leg_calibration::leg_measure& leg : post.legs) {
    if (!leg.measured) {
      transport_log("[bond] " + leg.name + " not measured.\n");
      continue;
    }
    if (!applied) {
      transport_log(std::format("[bond] {} measured {} kbps -> no weight set\n",
                                leg.name,
                                static_cast<int>(leg.capacity_kbps)));
      continue;
    }
    transport_log(
        std::format("[bond] {} measured {} kbps -> weight {}\n",
                    leg.name,
                    static_cast<int>(leg.capacity_kbps),
                    measured_weight(ctx.lib.output_cfg.uplinks, leg.name)));
  }
  ctx.ui->refresh_uplinks_label();
  if (applied) {
    ctx.ui->set_upload_calibration(
        std::format("weights set from {} legs", post.legs.size()), false);
    return;
  }
  ctx.ui->set_upload_calibration("no weight was set - a leg went unmeasured",
                                 true);
}
}  // namespace

// One worker for every leg, and the first failed leg ends the loop.
static void start_bond_calibration()
{
  if (ctx.ui == nullptr) {
    return;
  }
  const bond_calibration::refusal why = bond_calibration::start_refusal(
      current_session_is_bridged(),
      ctx.lib.is_running.load(std::memory_order_acquire),
      ctx.lib.output_cfg.uplinks.size(),
      g_probe.running());
  if (why != bond_calibration::refusal::none) {
    ctx.ui->set_upload_calibration(bond_calibration::refusal_text(why), true);
    transport_log(std::format("Bond calibration: {}.\n",
                              bond_calibration::refusal_text(why)));
    return;
  }
  std::vector<std::string> names;
  names.reserve(ctx.lib.output_cfg.uplinks.size());
  for (const uplink::config& u : ctx.lib.output_cfg.uplinks) {
    names.push_back(u.name);
  }
  const std::string destination = ctx.lib.output_cfg.address;
  const int encode_kbps =
      ctx.lib.encode_cfg.bitrate.load(std::memory_order_relaxed);
  stop_upload_probe();
  if (ctx.transporter == nullptr) {
    ctx.transporter = std::make_unique<transport>();
  }
  const bool started = g_probe.start(
      [names, destination, encode_kbps]
      {
        std::vector<leg_calibration::leg_measure> legs;
        for (std::size_t i = 0; i < names.size(); ++i) {
          const std::string& name = names[i];
          ctx.ui->set_upload_calibration(
              std::format("measuring {} ({}/{})", name, i + 1, names.size()),
              false);
          output_config probe_cfg = ctx.lib.output_cfg;
          probe_cfg.uplinks = {{name, 100}};
          probe_cfg.bandwidth = calibrate::probe_bandwidth_kbps(encode_kbps);
          ctx.transporter->destroy_sender();
          if (!ctx.transporter->setup_rist_sender(probe_cfg)) {
            transport_log("Bond calibration: the sender would not bind " + name
                          + " to " + destination + ".\n");
            legs.push_back({name, false, 0.0});
            break;
          }
          const upload_probe::hooks hooks {
              .keep_running =
                  []
              {
                return !g_probe.cancel_requested()
                    && !ctx.lib.is_running.load(std::memory_order_acquire);
              },
          };
          const upload_probe::outcome outcome =
              calibrate::run_probe(*ctx.transporter, encode_kbps, hooks);
          ctx.transporter->destroy_sender();
          legs.push_back(
              {name, outcome.ok, static_cast<double>(outcome.upload_kbps)});
          if (!outcome.ok) {
            break;
          }
        }
        auto post = std::make_shared<bond_measure_post>();
        post->legs = std::move(legs);
        ctx.ui->post([post] { bond_measure_apply(*post); });
      });
  if (!started) {
    ctx.ui->set_upload_calibration("already measuring", false);
    return;
  }
  transport_log("Bond calibration: measuring " + std::to_string(names.size())
                + " legs to " + destination + ".\n");
}

// Whether THIS allocation should run the ramp (calibrate/probe_policy.h): the
// figure is reused while it describes this destination and is inside its
// window, because the ramp writes test traffic to a node that is already
// carrying the session. Only a missing, foreign or stale figure -- or the
// operator's own Calibrate upload press -- starts a new one.
static void calibrate_upload_if_needed()
{
  if (ctx.ui == nullptr) {
    return;
  }
  const std::string destination = ctx.lib.output_cfg.address;
  const int encode_kbps =
      ctx.lib.encode_cfg.bitrate.load(std::memory_order_relaxed);
  const upload_measurement measured = upload_measurement_now();
  const probe_policy::decision plan =
      probe_policy::decide(measured.kbps,
                           measured.destination,
                           measured.taken_at,
                           destination,
                           encode_kbps,
                           ctx.lib.is_running.load(std::memory_order_acquire),
                           std::time(nullptr));
  switch (plan) {
    case probe_policy::decision::fresh:
      transport_log(
          std::format("Uplink probe: not run - {} kbps measured {} still "
                      "describes this link. Press Calibrate upload to measure "
                      "it again.\n",
                      measured.kbps,
                      measured.taken_at));
      refresh_upload_display();
      return;
    case probe_policy::decision::run:
      transport_log("Uplink probe: no usable figure for " + destination
                    + " - measuring.\n");
      calibrate_upload();
      return;
    case probe_policy::decision::no_destination:
    case probe_policy::decision::no_bitrate:
      transport_log(std::format("Uplink probe: not run - {}.\n",
                                probe_policy::describe(plan)));
      return;
    case probe_policy::decision::streaming:
      // Nothing to do: the stream owns the sender the ramp would rebuild.
      return;
  }
}

static auto rist_log_cb(void* /*arg*/,
                        enum rist_log_level /*log_level*/,
                        const char* msg) -> int
{
  if (ctx.ui != nullptr && msg != nullptr) {
    // A dead leg makes librist report every packet it cannot send, which would
    // bury this pane at the moment the operator needs it. The filter folds that
    // one class of message into a line a second and passes everything else
    // through untouched.
    static librist_log_filter filter;
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::steady_clock::now().time_since_epoch())
                         .count();
    for (const std::string& line : filter.on_line(msg, now)) {
      ctx.ui->transport_log_append(line);
    }
  }
  return 1;
}

// One link sample a second while the session's flow is on the wire
// (TELEMETRY_CONTRACT.md). This end is the sender: it reports its own counters
// and its peer's reports, and every figure it cannot observe is sent as null --
// a zero would be an observation ("nothing was lost") nobody made.
static void report_link_sample()
{
  static std::atomic<std::int64_t> last_ms {0};
  const std::int64_t now_ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now().time_since_epoch())
          .count();
  if (now_ms - last_ms.load(std::memory_order_relaxed) < k_link_sample_gap_ms) {
    return;
  }
  last_ms.store(now_ms, std::memory_order_relaxed);

  std::shared_ptr<backplane::link_sample_reporter> reporter;
  {
    std::lock_guard<std::mutex> guard(link_samples_mutex);
    reporter = g_link_samples;
  }
  if (!reporter) {
    return;
  }

  // The session's own record is the attribution: no session, no sample.
  const std::optional<hosted_session> held = settings::load_hosted_session();
  if (!held.has_value() || held->session_id.empty()) {
    return;
  }
  if (held->control_token.empty()) {
    // Show-once: a session read back from the portal does not restate its
    // token, and the device token authenticates the device rather than the
    // session. With no retained token there is nothing to authenticate a
    // sample with, so none is sent for this session.
    return;
  }

  peer_stats::aggregate peers;
  {
    std::lock_guard<std::mutex> guard(ctx.lib.stats.mutex);
    peers = ctx.lib.stats.peers.total();
  }
  if (!peers.any) {
    // No leg has reported yet, so there is nothing observed to report.
    return;
  }

  const backplane::link_sample_result result =
      reporter->report(held->session_id,
                       held->control_token,
                       backplane::link_reading_from(peers));

  if (result.ok) {
    if (g_link_samples_failing.exchange(false)) {
      transport_log("Link samples: the backplane is accepting them again.\n");
    }
    return;
  }
  if (!g_link_samples_failing.exchange(true)) {
    transport_log("Link samples stopped: " + result.error + "\n");
  }
}

// Build the reporter for the flow this Start is about to put on the wire. The
// credential is the control token retained from the allocation, and the
// destination must be the one that allocation named: a sample describes the
// session's flow, never a hand-typed address.
static void open_link_samples()
{
  std::shared_ptr<backplane::link_sample_reporter> reporter;
  const std::optional<hosted_session> held = settings::load_hosted_session();
  if (held.has_value() && !held->session_id.empty()
      && !held->control_token.empty() && !ctx.lib.hosted.backplane_url.empty())
  {
    const std::string target =
        held->encoder_target.empty() ? held->rist_url : held->encoder_target;
    if (!target.empty() && target == ctx.lib.output_cfg.address) {
      secrets::register_secret(held->control_token);
      reporter = std::make_shared<backplane::link_sample_reporter>(
          make_link_sample_transport(ctx.lib.hosted.backplane_url));
    }
  }

  std::lock_guard<std::mutex> guard(link_samples_mutex);
  g_link_samples = std::move(reporter);
  g_link_samples_failing.store(false);
}

static void close_link_samples()
{
  std::lock_guard<std::mutex> guard(link_samples_mutex);
  g_link_samples.reset();
}

static auto status_context(const source_geometry& geometry)
    -> core::collect_context;

// One document per stats interval, collected and written under the one FLTK
// lock.
static void publish_status()
{
  // The geometry read takes the encode pipeline's lock; never under the FLTK
  // one.
  source_geometry geometry;
  if (const auto encoder = ctx.lib.encoder_ptr.load()) {
    geometry = encoder->source_geometry_now();
  }
  ctx.ui->lock();
  const core::collect_context status_ctx = status_context(geometry);
  core::status_snapshot snapshot;
  {
    std::lock_guard<std::mutex> guard(ctx.lib.stats.mutex);
    snapshot = core::collect_status(ctx.lib.stats, status_ctx);
  }
  ctx.ui->set_status(snapshot);
  ctx.ui->unlock();
}

static auto rist_stats_cb(const rist_stats& stats)
{
  if (ctx.ui != nullptr) {
    auto encoder_snapshot = ctx.lib.encoder_ptr.load();
    int new_bitrate = 0;
    // got_rist_statistics reports the new bitrate itself under its single lock;
    // no second lock here, which also closes the window in which the OOB
    // callback could change current_bitrate between the decision and this read.
    if (stats::got_rist_statistics(
            stats, &ctx.lib.stats, ctx.lib.encode_cfg, &new_bitrate)
        && encoder_snapshot)
    {
      encoder_snapshot->set_encode_bitrate(new_bitrate);
    }
    publish_status();
  }

  // After the sample above, so the reading includes this interval. Telemetry is
  // not a display: it is reported whether or not a UI is attached.
  report_link_sample();
}

static void rist_oob_cb(const uint8_t* data, size_t size)
{
  if (size != sizeof(wan_telemetry) || data == nullptr) {
    return;
  }
  wan_telemetry tel;
  std::memcpy(&tel, data, sizeof(tel));
  const uint32_t rtt_ms = ntohl(tel.worst_case_rtt);

  {
    std::lock_guard<std::mutex> guard(ctx.lib.stats.mutex);
    ctx.lib.stats.wan_quality = tel.link_quality;
    ctx.lib.stats.wan_rtt = rtt_ms;
  }

  if (ctx.ui != nullptr) {
    ctx.ui->lock();
    ctx.ui->set_wan_telemetry(static_cast<int>(tel.link_quality),
                              static_cast<int>(rtt_ms));
    ctx.ui->unlock();
  }

  if (ctx.lib.encode_cfg.scaling_source.load(std::memory_order_relaxed)
      != bitrate_source::remote_oob)
  {
    return;
  }

  auto encoder_snapshot = ctx.lib.encoder_ptr.load();
  int new_bitrate = 0;
  if (stats::scale_encoder_bitrate(static_cast<double>(tel.link_quality),
                                   &ctx.lib.stats,
                                   ctx.lib.encode_cfg,
                                   &new_bitrate)
      && encoder_snapshot)
  {
    encoder_snapshot->set_encode_bitrate(new_bitrate);
  }
}

static bool run_transport();
static bool current_session_is_bridged();
// The link speed of the interface a bridged session leaves by, or 0 when the
// route to the destination does not name one. Defined beside
// current_session_is_bridged().
static int bridged_interface_mbps();
// States, before the stream starts, that the measured uplink cannot carry the
// encode rate. Defined beside current_session_is_bridged().
static void warn_upload_below_payload();
static void ensure_hosted_watchdog();
static void stop_hosted_watchdog();

// Reflect the encode lifecycle in the UI. This is called from the SEND thread;
// the setters take the UI lock themselves, and Stop releases it before joining
// this thread.
static void publish_encode_state(encode_state state)
{
  if (ctx.ui == nullptr) {
    return;
  }
  // DT-28: calibration is a PRE-START action, so both buttons are off while a
  // stream is starting or up. The bridge refuses a mid-stream probe itself --
  // the plugin's pre-start guard -- and this is the operator-facing half of the
  // same rule, so the answer arrives before the press rather than after it.
  const bool calibrate_enabled =
      state == encode_state::idle || state == encode_state::failed;
  ctx.ui->set_encode_state(encode_state_text(state),
                           state == encode_state::failed);
  ctx.ui->set_bridge_calibrate_enabled(calibrate_enabled);
  // The upload probe is a pre-start action for the same reason, and writes test
  // traffic at the session's own destination: off while a stream is up.
  ctx.ui->set_upload_calibrate_enabled(calibrate_enabled);
}

// Set by the sender thread as its last act. A stop waits on this instead of
// joining blindly: a join has no deadline, and the End Session action has to be
// able to report a sender that will not leave its loop rather than hang on it.
static std::atomic_bool g_encode_worker_done {false};

// Set when a Start fails before an encoder exists, so state() has a phase to
// read.
static std::atomic_bool g_encode_failed {false};
// Read by state(): a stop in flight is not a stream, however is_running lags.
static std::atomic_bool g_stop_in_flight {false};

static void run_loop()
{
  ctx.lib.is_running = true;
  {
    std::lock_guard<std::mutex> guard(ctx.lib.stats.mutex);
    ctx.lib.stats.current_bitrate =
        ctx.lib.encode_cfg.bitrate.load(std::memory_order_relaxed);
    ctx.lib.stats.previous_quality = 0.0;
  }

  // Create and configure the RIST sender HERE, on this background thread —
  // never on the FLTK UI thread. rist_destroy()/initSender can block (thread
  // joins, DNS), and recreating the transporter while this loop sends to it is
  // a use-after-free. The RIST output address is read from output_cfg, which
  // the address field updates directly without touching the live sender.
  if (!run_transport()) {
    // run_transport() states the reason (no destination, or an encryption
    // request this build cannot honour) in the pane the operator is looking at;
    // this branch only puts the lifecycle back to failed.
    ctx.lib.is_running = false;
    g_encode_failed.store(true, std::memory_order_release);
    publish_encode_state(encode_state::failed);
    return;
  }

  auto encoder = std::make_shared<encode>(ctx.lib.input_cfg,
                                          ctx.lib.encode_cfg,
                                          ctx.lib.run_flag,
                                          &encode_log,
                                          &input_status);
  ctx.lib.encoder_ptr.store(encoder);

  encoder->run_encode_thread();
  publish_encode_state(encoder->state.load(std::memory_order_relaxed));

  while (ctx.lib.is_running.load(std::memory_order_acquire)) {
    // A pipeline error stops play_pipeline() but used to leave this loop
    // spinning on an empty sink forever, identical to a healthy stream. Stop
    // the loop and surface the failure instead (C2).
    if (encoder->state.load(std::memory_order_relaxed) == encode_state::failed)
    {
      encode_log(
          "\n*** Encode failed: the pipeline is no longer running. "
          "Press Stop, fix the cause, then Start. ***\n");
      ctx.lib.is_running = false;
      break;
    }

    auto vidbuf = encoder->pull_video_buffer();
    if (!vidbuf.buf_data.empty() && ctx.transporter) {
      if (!ctx.transporter->send_buffer(vidbuf.buf_data, 0)) {
        // rist-cpp's sendData returns false when the sender has no live context
        // (and emits no log in a release build); stop rather than spin (C3).
        encode_log(
            "\n*** RIST send failed: the sender is no longer live. "
            "Press Stop, then Start to rebuild it. ***\n");
        encoder->state.store(encode_state::failed, std::memory_order_relaxed);
        ctx.lib.is_running = false;
        break;
      }
      if (encoder->state.load(std::memory_order_relaxed)
          == encode_state::starting) {
        encoder->state.store(encode_state::streaming,
                             std::memory_order_relaxed);
        publish_encode_state(encode_state::streaming);
      }
    } else if (vidbuf.buf_data.empty()) {
      // Pipeline torn down or returned no data; back off briefly to avoid
      // spinning on a dead sink.
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
  }
  // The loop leaves only when the operator stopped it or the encode failed, and
  // at this moment `encoder->state` is still `streaming`: teardown is what sets
  // idle, and teardown runs later on the UI thread. Republishing the stored
  // state here therefore put "Streaming" back on a stopped encoder, with Start
  // enabled and Stop greyed — the operator's only feedback about whether the
  // press worked. Report what is true now.
  publish_encode_state(encoder->state.load(std::memory_order_relaxed)
                               == encode_state::failed
                           ? encode_state::failed
                           : encode_state::idle);

  // NOTE: we do NOT rist_destroy() here. stop() joins this thread from the UI
  // thread; if we tore the sender down here, librist's stats callback (which
  // takes the UI lock) would deadlock against that join. The sender is left
  // connected-but-silent (callbacks nulled in stop()) and is destroyed on the
  // NEXT Start (run_transport(), this thread) or at exit, when no lock is held.
}

// ---------------------------------------------------------------------------
// Bridge (LAN) control (DT-19, DT-21). The encoder is the actuator: it finds
// the bridge on the LAN, claims it once, and applies the configuration the
// portal recorded. The bridge never contacts the backplane and holds no fleet
// credential (BACKPLANE.md §49).
//
// This is the LAN-side slice: find, claim and apply all work with NO hosted
// backend, because a claim's token comes FROM the bridge. Only the token's
// SOURCE changes when the portal is wired in -- path A has the credential
// endpoint hand over a token the portal already holds, instead of claiming a
// virgin bridge.
//
// Every action runs on a tracked background thread: bridge::discover() blocks
// by design and must never touch the FLTK thread. The worker also never writes
// the config directly -- it goes through user_interface::set_bridge_*, which
// takes the FLTK lock and updates the model and the widgets together.
// ---------------------------------------------------------------------------

namespace
{
// Long enough for a bridge to answer an mDNS query on a quiet LAN, short enough
// that a missing bridge is not a hang.
constexpr auto k_bridge_window = std::chrono::milliseconds(1500);

// The same window for a camera advertisement (MC4).
constexpr auto k_cam_window = std::chrono::milliseconds(1500);

// The operator may type a bare host; the bridge's own destination list wants a
// URL.
auto as_rist_url(const std::string& address) -> std::string
{
  if (address.empty() || address.rfind("rist://", 0) == 0) {
    return address;
  }
  return "rist://" + address;
}

// What we push to the bridge: where it listens, and where it forwards. Only
// non-empty values are sent -- reconcile replaces the output list WHOLESALE, so
// an empty entry would be a destructive no-op rather than a no-op. The shape
// itself comes from bridge_desired_config(), which is the one definition of
// what a bridge accepts: `address` inside an output and nothing else, because
// rpcd refuses the whole adopt on any other key.
auto bridge_desired(const bridge_control_config& cfg) -> nlohmann::json
{
  bridge::actuate_request req;
  req.listen_url = cfg.listen_url;
  req.listen_miface = cfg.listen_miface;
  req.interface_name = cfg.interface_name;
  req.encrypt_wan_leg = cfg.encrypt_wan_leg;

  hosted_session session;
  session.rist_url = as_rist_url(cfg.forward_to);

  nlohmann::json desired = bridge::bridge_desired_config(req, session);
  if (session.rist_url.empty()) {
    // Reconcile replaces the destination list wholesale, so an empty list here
    // would clear the bridge's destinations rather than leave them alone.
    desired.erase("outputs");
  }
  return desired;
}

// DT-19: discovery is a convenience, never a dependency. When the browse finds
// nothing and the operator typed an address, that address stands in and the
// ubus call becomes the thing that decides whether a bridge is really there.
auto bridge_discovery(const bridge_control_config& cfg)
    -> bridge::bridge_client::discover_fn
{
  return [cfg](std::chrono::milliseconds window)
  {
    auto found = bridge::discover(window);
    if (found.empty() && !cfg.address.empty()) {
      bridge::mdns::service manual;
      manual.instance = cfg.bridge_uid.empty() ? "manual" : cfg.bridge_uid;
      manual.address = cfg.address;
      found.push_back(std::move(manual));
    }
    return found;
  };
}

auto make_bridge_client(const bridge_control_config& cfg)
{
  return bridge::bridge_client(
      bridge_discovery(cfg),
      [](const std::string& base_url,
         const std::string& token) -> std::unique_ptr<bridge::ubus_client>
      {
        // make_ubus_transport registers the token as a secret, so it cannot
        // reach a log pane even if a request is logged (H2).
        return std::make_unique<bridge::ubus_client>(
            base_url, token, bridge::make_ubus_transport(token));
      });
}

auto bridge_request(const bridge_control_config& cfg, bool allow_claim)
    -> bridge::reconcile_request
{
  bridge::reconcile_request request;
  request.bridge_uid = cfg.bridge_uid;
  request.known_token = cfg.token;
  request.allow_claim = allow_claim;
  // Who is claiming, so the bridge can record WHICH controller took it. The
  // claim is unauthenticated (the token comes FROM the bridge), so this is a
  // self-asserted hint, never a trust decision -- and the only identity we can
  // honestly offer is the portal's device id, which exists only once signed in.
  if (ctx.lib.hosted.device_id != 0) {
    request.encoder_uid = "device-" + std::to_string(ctx.lib.hosted.device_id);
  }
  return request;
}
}  // namespace

// Defined below, after the bridge actions that call it.
static void report_bridge(const bridge::reconcile_outcome& outcome);

// Browse and report what is there. Reads only: it never claims, so pressing
// Find before Claim cannot take the bridge from anyone.
static void bridge_find()
{
  const bridge_control_config cfg = ctx.lib.bridge_ctl;
  if (ctx.ui != nullptr) {
    ctx.ui->set_bridge_message("Looking for a bridge...", false);
  }
  track_control_thread(std::thread(
      [cfg]
      {
        const auto match =
            bridge::find_bridge(bridge_discovery(cfg)(k_bridge_window),
                                bridge_request(cfg, /*allow_claim=*/false));
        if (!match.found) {
          transport_log("Bridge: " + match.error + "\n");
          if (ctx.ui != nullptr) {
            ctx.ui->set_bridge_message(match.error, true);
          }
          return;
        }

        const auto& service = match.service;
        // Only a fingerprint is ever advertised, never the token (DT-21). The
        // label comes from the pure helper so the manual-address case -- where
        // nothing is advertised at all -- cannot claim a bridge is virgin.
        const std::string state =
            bridge::bridge_state_label(service, !cfg.token.empty());
        transport_log("Bridge found: " + state + "\n");
        if (ctx.ui != nullptr) {
          ctx.ui->set_bridge_discovered(
              service.instance, service.address, state, false);
        }
      }));
}

// ---------------------------------------------------------------------------
// Capture sources (MC4): browse the LAN for JPEG XS cameras and fill the
// picker so a discovered camera can be used as an INPUT.
//
// mDNS is a LISTING, never a control channel (DT-23.3): this only reads. The
// authenticated registry path (adopt, MC5) records cameras in the backplane;
// it is not needed to consume one, so the encoder uses whatever is on the LAN.
//
// bridge::discover() blocks by design, so this runs on the same tracked
// background thread as the bridge actions and the results go through
// user_interface::set_capture_sources, which takes the FLTK lock -- a worker
// never touches the config or a widget directly.
// ---------------------------------------------------------------------------
static void refresh_capture_sources()
{
  if (ctx.ui != nullptr) {
    ctx.ui->set_capture_sources({}, "Searching for cameras...", false);
  }
  track_control_thread(std::thread(
      []
      {
        const auto found =
            bridge::discover(k_cam_window, bridge::mdns::k_cam_service);
        std::vector<std::pair<std::string, std::string>> sources;
        sources.reserve(found.size());
        for (const auto& svc : found) {
          // Select by NAME: the advertised `name`, else the instance. The
          // resolution/fps ride along so the operator can tell two cameras
          // apart at a glance.
          std::string label = svc.txt_value("name");
          if (label.empty()) {
            label = svc.instance;
          }
          const std::string resolution = svc.txt_value("resolution");
          const std::string fps = svc.txt_value("fps");
          if (!resolution.empty()) {
            label += " (" + resolution;
            label += fps.empty() ? ")" : std::format(" @ {} fps)", fps);
          }
          // The A record address is what the reader routes toward and filters
          // on; the SRV target is the honest fallback when it did not resolve.
          sources.emplace_back(label,
                               svc.address.empty() ? svc.host : svc.address);
        }
        const std::string message =
            sources.empty()
                ? std::string {"No cameras found - is the node advertising "
                               "_obr-cam._udp?"}
                : std::format("Found {} camera{}.",
                              sources.size(),
                              sources.size() == 1 ? "" : "s");
        transport_log("Capture: " + message + "\n");
        if (ctx.ui != nullptr) {
          ctx.ui->set_capture_sources(sources, message, false);
        }
      }));
}

// Claim a virgin bridge (DT-21 path C). Only ever valid with no token held: the
// bridge mints one and stores only its hash, so a bridge we already hold a
// token for must not be claimed again.
static void bridge_claim()
{
  const bridge_control_config cfg = ctx.lib.bridge_ctl;
  if (!cfg.token.empty()) {
    transport_log("Bridge: this encoder already holds a pair token.\n");
    if (ctx.ui != nullptr) {
      ctx.ui->set_bridge_message("Already claimed by this encoder", false);
    }
    return;
  }
  if (ctx.ui != nullptr) {
    ctx.ui->set_bridge_message("Claiming...", false);
  }
  track_control_thread(std::thread(
      [cfg]
      {
        auto client = make_bridge_client(cfg);
        // No desired state: claim only. An empty desired state never reaches
        // reconcile, so nothing on the bridge is overwritten.
        const auto outcome = client.reconcile(
            bridge_request(cfg, /*allow_claim=*/true), k_bridge_window);
        if (!outcome.ok) {
          transport_log("Bridge claim failed: " + outcome.error + "\n");
          if (ctx.ui != nullptr) {
            ctx.ui->set_bridge_message("Claim failed: " + outcome.error, true);
          }
          return;
        }
        bridge_token_store::remember(ctx.lib.bridge_ctl, outcome.new_token);
        save_settings_to_disk();
        if (ctx.ui != nullptr) {
          // Handed out exactly once; the bridge keeps only the hash from here
          // on.
          ctx.ui->set_bridge_token(outcome.new_token);
          ctx.ui->set_bridge_discovered(outcome.report.bridge_uid,
                                        outcome.report.address,
                                        "Claimed " + outcome.report.bridge_uid,
                                        false);
        }
        transport_log("Bridge claimed: " + outcome.report.bridge_uid + ".\n");
        report_bridge(outcome);
      }));
}

// Apply the desired state with the token we hold.
// Ask the bridge to calibrate: measure every WAN leg, set the shaper and the
// bond weights from those measurements, and confirm the result (DT-28). An
// on-demand operator action taken at a venue BEFORE a stream -- the bridge
// refuses while one is up. BLOCKING (it runs the bandwidth test once per leg
// per repeat, so about a minute), so it goes on a tracked background thread
// like every other control action, and the UI never waits on it.
static void bridge_calibrate()
{
  const bridge_control_config cfg = ctx.lib.bridge_ctl;
  if (ctx.ui != nullptr) {
    ctx.ui->set_bridge_calibration("Calibrating - measuring each WAN leg...",
                                   false);
  }
  track_control_thread(std::thread(
      [cfg]
      {
        auto client = make_bridge_client(cfg);
        const auto outcome = client.calibrate(
            bridge_request(cfg, /*allow_claim=*/false), k_bridge_window);
        if (outcome.ok && outcome.aggregate_kbps > 0) {
          // The measured aggregate is the link budget a hosted session sizes
          // its transcode target from. A refused or empty run measured nothing,
          // so an earlier figure stands.
          ctx.lib.bridge_link_budget_kbps.store(outcome.aggregate_kbps,
                                                std::memory_order_relaxed);
        }
        const std::string text = bridge::format_calibration(outcome);
        transport_log("Bridge calibration: " + text + "\n");
        if (ctx.ui != nullptr) {
          ctx.ui->set_bridge_calibration(text, !outcome.ok);
        }
      }));
}

static void bridge_apply()
{
  const bridge_control_config cfg = ctx.lib.bridge_ctl;
  if (cfg.token.empty()) {
    if (ctx.ui != nullptr) {
      ctx.ui->set_bridge_message("Claim the bridge first - no pair token held",
                                 true);
    }
    return;
  }
  const auto desired = bridge_desired(cfg);
  if (desired.empty()) {
    if (ctx.ui != nullptr) {
      ctx.ui->set_bridge_message(
          "Nothing to apply: set the listen url and a forwarding target", true);
    }
    return;
  }
  if (const std::string warning =
          bridge::join_warning(desired.value("listen_url", std::string {}));
      !warning.empty())
  {
    transport_log("Bridge: " + warning + "\n");
  }
  if (cfg.encrypt_wan_leg) {
    transport_log(
        "Bridge: a manual apply has no session key, so the WAN leg stays "
        "clear; WAN encryption applies to an allocated session.\n");
  }
  if (ctx.ui != nullptr) {
    ctx.ui->set_bridge_message("Applying...", false);
  }
  track_control_thread(std::thread(
      [cfg, desired]
      {
        auto client = make_bridge_client(cfg);
        auto request = bridge_request(cfg, /*allow_claim=*/false);
        request.desired = desired;
        const auto outcome = client.reconcile(request, k_bridge_window);
        if (!outcome.ok) {
          transport_log("Bridge apply failed: " + outcome.error + "\n");
          if (ctx.ui != nullptr) {
            ctx.ui->set_bridge_message("Apply failed: " + outcome.error, true);
          }
          return;
        }
        // Report what the BRIDGE now says, not what we asked for.
        const std::string managed =
            outcome.report.managed ? "managed" : "unmanaged";
        std::string state =
            outcome.report.bridge_uid + " - applied, " + managed;
        if (!outcome.report.last_error.empty()) {
          state += " (" + outcome.report.last_error + ")";
        }
        transport_log("Bridge: " + state + "\n");
        report_bridge(outcome);
        if (ctx.ui != nullptr) {
          ctx.ui->set_bridge_discovered(
              outcome.report.bridge_uid, outcome.report.address, state, false);
        }
      }));
}

// Report a bridge to the portal. Only meaningful when signed in: with no device
// token there is no account to report to, and the LAN-side path deliberately
// works without one (a claim's token comes FROM the bridge). The body is built
// from the advertisement the outcome came from, because the address and the API
// version live in the TXT record. The token travels ONLY on the report that
// follows a claim -- that is the one moment the portal can learn it, since the
// bridge keeps just a hash and a routine health update must not blank it.
static void report_bridge(const bridge::reconcile_outcome& outcome)
{
  const hosted_config cfg = ctx.lib.hosted;
  if (cfg.device_token.empty() || cfg.backplane_url.empty()) {
    return;  // self-host-only: nothing to report to
  }
  const auto service = outcome.service;
  const auto report = outcome.report;
  const std::string new_token = outcome.new_token;
  track_control_thread(std::thread(
      [cfg, service, report, new_token]
      {
        bridge::bridge_reporter reporter(
            cfg.backplane_url,
            cfg.device_token,
            make_bridge_reporter_transport(cfg.backplane_url,
                                           cfg.device_token));
        const auto result = reporter.report(service, report, new_token);
        if (!result.ok) {
          transport_log("Bridge report failed: " + result.error + "\n");
          return;
        }
        transport_log("Bridge reported to the portal (id "
                      + std::to_string(result.bridge_id) + ").\n");
      }));
}

// ---------------------------------------------------------------------------
// Hosted sign-in (BACKPLANE §2, RFC 8628). Until this completes, the encoder is
// SELF-HOST-ONLY: with no device token the portal half -- bridge reporting and
// the credential fetch -- has no runtime path at all.
//
// Runs on a tracked background thread because polling waits between attempts.
// ---------------------------------------------------------------------------

namespace
{
// Set when the operator signs out, or abandons the sign-in, so an in-flight
// poll stops instead of polling for the code's full ten-minute life.
std::atomic<bool> g_hosted_signin_cancel {false};
}  // namespace

static void hosted_sign_in()
{
  const hosted_config cfg = ctx.lib.hosted;
  const std::string encoder_name = ctx.lib.encoder_name;
  if (cfg.backplane_url.empty()) {
    if (ctx.ui != nullptr) {
      ctx.ui->set_hosted_state("Set the backplane URL first", true);
    }
    return;
  }

  g_hosted_signin_cancel.store(false);
  if (ctx.ui != nullptr) {
    ctx.ui->set_hosted_state("Asking the backplane for a sign-in code...",
                             false);
  }

  track_control_thread(std::thread(
      [cfg, encoder_name]
      {
        backplane::device_auth auth(
            cfg.backplane_url, make_device_auth_transport(cfg.backplane_url));

        std::string error;
        auto code =
            auth.start(encoder_name, "linux", machine_hostname(), error);
        if (!code.valid()) {
          transport_log("Hosted sign-in failed: " + error + "\n");
          if (ctx.ui != nullptr) {
            ctx.ui->set_hosted_state("Sign-in failed: " + error, true);
          }
          return;
        }

        // The user_code is meant to be READ OUT, so it belongs in the UI and
        // the log. The device_code behind it is the secret, and is never shown.
        const std::string instruction =
            "Approve " + code.user_code + " at " + code.verification_uri;
        transport_log("Hosted sign-in: " + instruction + "\n");
        if (ctx.ui != nullptr) {
          ctx.ui->set_hosted_state(instruction, false);
        }

        auto outcome = auth.wait_for_approval(
            code, [] { return g_hosted_signin_cancel.load(); });

        if (!outcome.approved()) {
          transport_log("Hosted sign-in: " + outcome.error + "\n");
          if (ctx.ui != nullptr) {
            ctx.ui->set_hosted_state("Sign-in failed: " + outcome.error, true);
          }
          return;
        }

        if (ctx.ui != nullptr) {
          ctx.ui->set_hosted_token(outcome.token);
          ctx.ui->set_hosted_ids(outcome.device_id, cfg.bridge_id);
          ctx.ui->set_hosted_state(
              "Signed in as device " + std::to_string(outcome.device_id),
              false);
        }
        transport_log("Hosted: signed in as device "
                      + std::to_string(outcome.device_id)
                      + ". Save settings to keep it.\n");

        // MT5.3: show what the host will DO before the operator allocates --
        // "YT (rtmp) -> transcode H.264". Read-only by construction: a
        // destination's transcode target is the portal's decision (DT-22), and
        // this is the one place the operator sees it without opening the
        // portal.
        backplane_client destinations_client(
            cfg.backplane_url,
            outcome.token,
            make_httplib_transport(cfg.backplane_url, outcome.token));
        const auto destinations = destinations_client.list_destinations();
        transport_log(
            destinations.ok ? format_destination_list(destinations.destinations)
                            : "Hosted: could not read the destination list ("
                    + destinations.error + "). Allocating still works.\n");
      }));
}

static void hosted_sign_out()
{
  // Stop an in-flight poll as well as clearing the token: otherwise a sign-in
  // the operator abandoned keeps polling and can re-sign them in.
  g_hosted_signin_cancel.store(true);
  if (ctx.ui != nullptr) {
    ctx.ui->set_hosted_token(std::string {});
    ctx.ui->set_hosted_state("Signed out.", false);
  }
  transport_log("Hosted: signed out (device token cleared).\n");
}

// ---------------------------------------------------------------------------
// ONE Allocate action (DT-20.1, DT-22). Allocate the hosted session, then -- if
// the portal put a bridge in the chain -- apply that bridge over the LAN and
// report it.
//
// One action, not three, because the bridge's upstream target IS the node the
// allocator picks: the bridge cannot be configured before the session exists,
// and split steps leave a window with a live session and nothing on the air.
//
// The encoder is the actuator -- it holds the device credential AND can see the
// customer LAN, which the backplane can do neither of (BACKPLANE.md §49).
//
// Blocks end to end (browse, ubus, HTTP), so it runs on a tracked background
// thread and reports through the thread-safe setters. It never writes a config
// directly and never renders a token.
// ---------------------------------------------------------------------------
// The allocation decided the chain; the encoder now has to push that decision
// to the receiver. Without this a hosted session allocates, bills, and fans out
// to NOTHING -- the node starts a receiver with no outputs, because the outputs
// live in the start body the allocation returned (BACKPLANE.md:264). Runs on
// the allocation worker, never the FLTK thread.
static void apply_allocation_to_receiver(const hosted_session& session,
                                         codec source_codec,
                                         const source_geometry& geometry,
                                         int ingest_kbps,
                                         int source_kbps,
                                         int link_budget_kbps)
{
  if (session.start_body_json.empty()) {
    transport_log("Allocated " + session.session_id
                  + " but the allocation carried no start body; the receiver is"
                    " left unconfigured.\n");
    return;
  }
  std::string err;
  if (control_client::start_hosted(session.control_url,
                                   session.control_token,
                                   session.start_body_json,
                                   source_codec,
                                   err,
                                   geometry.fps,
                                   ingest_kbps,
                                   geometry.width,
                                   geometry.height,
                                   source_kbps,
                                   link_budget_kbps))
  {
    transport_log("Receiver configured for session " + session.session_id
                  + ".\n");
  } else {
    transport_log("Receiver start failed: " + err + "\n");
  }
}

// ---------------------------------------------------------------------------
// E4: the held-session watchdog.
//
// A held session means the node should be on its standby slate until the
// operator starts (or ends) the session. If the node restarts -- a reboot, an
// OOM-killed container -- it comes back with no /start body at all: no outputs,
// no slate, and a portal that still bills for a session carrying nothing. The
// encoder is the only side that knows the body, so it re-posts it.
//
// What it must NEVER do is allocate. A fresh allocation is a fresh session id,
// which is a different RIST destination and therefore a different video, and it
// orphans the one the operator is paying for.
//
// The loop reads the persisted session each tick rather than caching it, which
// is what makes "End Session cleared the file" stop the poll without any
// cross-thread signalling: no file, no session, no poll.
// ---------------------------------------------------------------------------
namespace
{
std::atomic<bool> g_watchdog_wake {false};  // ask the loop to leave now
std::atomic<bool> g_watchdog_live {false};  // the thread is still in its loop
std::atomic<bool> g_shutdown {false};  // the app is exiting
std::mutex g_watchdog_mutex;
std::thread g_watchdog;

// A sleep that stays answerable: shutdown must not wait out a five-minute
// retry, and Stop/Start must not wait out a poll interval.
bool interruptible_sleep(int seconds)
{
  for (int i = 0; i < seconds * 10; ++i) {
    if (g_watchdog_wake.load(std::memory_order_acquire)
        || g_shutdown.load(std::memory_order_acquire))
    {
      return false;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  return true;
}
}  // namespace

// Re-post the stored start body to the receiver. The rebuild is what gives a
// restarted node its outputs and its slate back; the receiver's /start is
// idempotent on an identical body, so a spurious re-post costs nothing.
static void repost_stored_start(const hosted_session& session)
{
  source_geometry geometry;
  // The encoder is not running while this poll does the work, so the geometry
  // is genuinely unknown here: zero is the contract's "unknown", and the
  // receiver then holds its slate at the feed's size instead of being told a
  // size this side is guessing at.
  if (auto encoder = ctx.lib.encoder_ptr.load()) {
    geometry = encoder->source_geometry_now();
  }
  transport_log(
      "Receiver was not running; re-posting the stored start body "
      "for "
      + session.session_id + ".\n");
  const int payload_kbps =
      ctx.lib.encode_cfg.bitrate.load(std::memory_order_relaxed);
  apply_allocation_to_receiver(
      session,
      ctx.lib.encode_cfg.selected_codec,
      geometry,
      rist_bandwidth_kbps(payload_kbps,
                          sizing_upload_kbps(session.is_bridged()),
                          session.is_bridged(),
                          session.is_bridged() ? bridged_interface_mbps() : 0),
      payload_kbps,
      ctx.lib.bridge_link_budget_kbps.load(std::memory_order_relaxed));
}

static void hosted_watchdog_loop()
{
  g_watchdog_live.store(true, std::memory_order_release);
  int failures = 0;
  bool failing = false;

  // One interval before the first probe: a session that was just configured by
  // an allocation is idle by definition, and asking immediately would re-post
  // the very body that allocation just sent.
  if (!interruptible_sleep(5)) {
    g_watchdog_live.store(false, std::memory_order_release);
    return;
  }

  while (!g_watchdog_wake.load(std::memory_order_acquire)
         && !g_shutdown.load(std::memory_order_acquire))
  {
    // While this encoder is sending, the node is not on standby and the poll
    // has nothing to say. The loop stays alive rather than exiting: a Stop
    // puts the node back on the slate, and the poll has to resume then.
    if (ctx.lib.is_running.load(std::memory_order_acquire)) {
      failures = 0;
      failing = false;
      if (!interruptible_sleep(2)) {
        break;
      }
      continue;
    }

    const std::optional<hosted_session> held = settings::load_hosted_session();
    if (!held.has_value()) {
      // End Session cleared it, or it was never there. Either way the poll is
      // done: it exists to hold a session, not to find one.
      transport_log(
          "Hosted watchdog: the session was ended; polling stopped.\n");
      break;
    }
    if (held->control_url.empty()) {
      transport_log(
          "Hosted watchdog: the held session has no control URL; "
          "polling stopped.\n");
      break;
    }

    const control_client::receiver_status st =
        control_client::status(held->control_url, held->control_token);
    const hold_poll_decision decision =
        decide_hold_poll(st.ok, st.is_running, failures);

    if (!st.ok) {
      ++failures;
      // Only the transition is logged: a node that stays down for an hour must
      // not fill the pane with the same line 40 times.
      if (!failing) {
        transport_log("Hosted watchdog: receiver status unavailable ("
                      + st.error + "); retrying with backoff.\n");
        failing = true;
      }
    } else {
      if (failing) {
        transport_log("Hosted watchdog: receiver answered again.\n");
        failing = false;
      }
      failures = 0;
      if (decision.repost_start) {
        repost_stored_start(*held);
      }
    }

    if (!interruptible_sleep(decision.next_poll_seconds)) {
      break;
    }
  }

  g_watchdog_live.store(false, std::memory_order_release);
}

static void ensure_hosted_watchdog()
{
  std::lock_guard<std::mutex> guard(g_watchdog_mutex);
  if (g_watchdog.joinable()) {
    if (g_watchdog_live.load(std::memory_order_acquire)) {
      return;  // already polling
    }
    g_watchdog.join();  // the previous loop ended on its own; reclaim it
  }
  g_watchdog_wake.store(false, std::memory_order_release);
  g_watchdog = std::thread(hosted_watchdog_loop);
}

static void stop_hosted_watchdog()
{
  g_watchdog_wake.store(true, std::memory_order_release);
  std::lock_guard<std::mutex> guard(g_watchdog_mutex);
  if (g_watchdog.joinable()) {
    g_watchdog.join();
  }
}

static void hosted_allocate()
{
  const hosted_config hosted = ctx.lib.hosted;
  const bridge_control_config bridge_cfg = ctx.lib.bridge_ctl;
  const std::string encoder_name = ctx.lib.encoder_name;
  // Copied on the UI thread: the worker below must never read ctx itself.
  const codec source_codec = ctx.lib.encode_cfg.selected_codec;
  // What the portal's transcode sizing needs and only this encoder can state:
  // its own encode bitrate. `measured_budget_kbps` is left empty on purpose --
  // the bridge does not relay WAN link statistics back to the encoder yet, so
  // there is no end-to-end measurement to send, and an estimate arriving under
  // that name would be read by the portal as one.
  bitrate_inputs bitrates;
  const int encode_kbps =
      ctx.lib.encode_cfg.bitrate.load(std::memory_order_relaxed);
  if (encode_kbps > 0) {
    bitrates.source_bitrate_kbps = static_cast<std::uint32_t>(encode_kbps);
  }
  // What the bridge last measured the WAN at. 0 until Calibrate has run, and
  // the transcode target then falls back to the sending rate bounded by the
  // transport ceiling.
  const int link_budget_kbps =
      ctx.lib.bridge_link_budget_kbps.load(std::memory_order_relaxed);

  if (hosted.backplane_url.empty() || hosted.device_token.empty()) {
    if (ctx.ui != nullptr) {
      ctx.ui->set_hosted_state(
          "Sign in first - allocation needs a device token", true);
    }
    return;
  }
  if (ctx.ui != nullptr) {
    ctx.ui->set_hosted_state("Allocating...", false);
  }

  track_control_thread(std::thread(
      [hosted,
       bridge_cfg,
       encoder_name,
       source_codec,
       encode_kbps,
       link_budget_kbps,
       bitrates]
      {
        backplane_client backplane(
            hosted.backplane_url,
            hosted.device_token,
            make_httplib_transport(hosted.backplane_url, hosted.device_token));
        // M2.7: the credentials reach disk the instant allocation returns,
        // before the session is used, so a crash cannot silently orphan a
        // billable allocation.
        backplane.set_persist([](const hosted_session& s)
                              { settings::save_hosted_session(s); });

        bridge::bridge_reporter reporter(
            hosted.backplane_url,
            hosted.device_token,
            make_bridge_reporter_transport(hosted.backplane_url,
                                           hosted.device_token));

        bridge::actuate_request request;
        // pop is left empty: the backplane places from the account's home POP.
        request.listen_url = bridge_cfg.listen_url;
        request.listen_miface = bridge_cfg.listen_miface;
        request.interface_name = bridge_cfg.interface_name;
        request.known_token = bridge_cfg.token;
        // Fallback only -- the portal's answer in the allocation is
        // authoritative.
        request.bridge_uid = bridge_cfg.bridge_uid;
        request.encoder_name = encoder_name;
        request.encrypt_wan_leg = bridge_cfg.encrypt_wan_leg;
        if (hosted.device_id != 0) {
          request.encoder_uid = "device-" + std::to_string(hosted.device_id);
        }

        auto client = make_bridge_client(bridge_cfg);
        bridge::actuator actuator(
            [&backplane, bitrates, host = machine_hostname()](
                const std::string& pop, const std::string& name)
            { return backplane.allocate(pop, name, bitrates, host); },
            [&client](const bridge::reconcile_request& req,
                      std::chrono::milliseconds window)
            { return client.reconcile(req, window); },
            [&reporter](const bridge::mdns::service& service,
                        const bridge::bridge_report& report,
                        const std::string& new_token)
            { return reporter.report(service, report, new_token); },
            [&reporter](long bridge_id, std::string& error)
            { return reporter.credential(bridge_id, error); });

        const auto outcome = actuator.run(request, k_bridge_window);

        // A live session is billable whether or not the rest worked, so it is
        // the first thing the operator hears about.
        if (!outcome.session.session_id.empty()) {
          transport_log(
              "Allocated: " + outcome.session.session_id
              + (outcome.bridged ? " via " + outcome.bridge_uid : " (direct)")
              + "\n");
        }

        if (!outcome.ok) {
          transport_log("Allocate failed: " + outcome.error + "\n");
          if (ctx.ui == nullptr) {
            return;
          }
          if (outcome.session.session_id.empty()) {
            ctx.ui->set_hosted_state("Allocate failed: " + outcome.error, true);
          } else {
            // Half-applied: the session EXISTS and is billable. Say it plainly
            // rather than reporting a bare failure that hides it.
            // The destination goes with it: this allocation produced no target,
            // and the previous one belongs to a session that is gone.
            ctx.ui->set_encoder_target(std::string {});
            ctx.ui->set_hosted_state("Allocated " + outcome.session.session_id
                                         + " but the bridge did not apply ("
                                         + outcome.error
                                         + ") - release or retry",
                                     true);
            ctx.ui->set_bridge_message("Bridge apply failed: " + outcome.error,
                                       true);
          }
          return;
        }

        if (!outcome.new_token.empty()) {
          bridge_token_store::remember(ctx.lib.bridge_ctl, outcome.new_token);
          save_settings_to_disk();
        }

        if (ctx.ui != nullptr) {
          ctx.ui->set_hosted_state(
              outcome.bridged
                  ? "Allocated " + outcome.session.session_id + " via "
                      + outcome.bridge_uid
                  : "Allocated " + outcome.session.session_id + " (direct)",
              false);
          // Display only: the app owns the secret and has persisted it.
          if (!outcome.new_token.empty()) {
            ctx.ui->set_bridge_token(outcome.new_token);
          }
          if (outcome.bridged) {
            ctx.ui->set_bridge_discovered(
                outcome.bridge_uid,
                std::string {},
                outcome.report.bridge_uid + " - applied, "
                    + (outcome.report.managed ? "managed" : "unmanaged"),
                false);
          }
          // Point the encoder at the chain the allocation decided: the bridge
          // when one is in the path, the node otherwise.
          ctx.ui->set_encoder_target(outcome.encoder_target);
          // The session is on disk and billable the moment allocation returns,
          // so End Session is live from here -- BEFORE the ramp, which takes
          // seconds. During a capacity run the operator must be able to close a
          // session the encoder is still measuring, and pressing End Session
          // cancels that ramp (hosted_end_session below).
          ctx.ui->set_hosted_session_held(true);
          // The session's key, and only on a DIRECT leg. A bridged session's
          // hop to the bridge is a clear LAN leg by design -- the bridge holds
          // the secret for its own WAN leg, and its decryptor rejects anything
          // encrypted.
          if (!outcome.bridged) {
            ctx.ui->set_session_psk(outcome.session.psk,
                                    outcome.session.psk_aes);
            // Sizing the sender is a DIRECT sender's problem, and the figure is
            // a property of the link, not of this allocation: it is reused
            // while it still describes the address the allocation produced.
            refresh_upload_display();
            calibrate_upload_if_needed();
          }
        }
        // The session exists and is billable, so the receiver must be told what
        // to fan out to even when there is no UI to report to. Its transcode
        // gop is a duration, so the encoder states it in frames at the snapped
        // rate it is actually running -- only this side can know that. The
        // source geometry rides along for the same reason: the receiver sizes
        // its standby slate from it, and a wrong size is a visible defect.
        source_geometry geometry;
        if (auto encoder = ctx.lib.encoder_ptr.load()) {
          geometry = encoder->source_geometry_now();
        }
        // The encoder is authoritative on the ingest rate: the portal's
        // transport row states a placeholder it cannot know (DT-22 sends only
        // the POP). The receiver gets the same ceiling the sender uses, so the
        // two ends size their recovery rings alike -- and the topology that
        // decides it is the allocation's, answered just above.
        apply_allocation_to_receiver(
            outcome.session,
            source_codec,
            geometry,
            rist_bandwidth_kbps(encode_kbps,
                                sizing_upload_kbps(outcome.bridged),
                                outcome.bridged,
                                outcome.bridged ? bridged_interface_mbps() : 0),
            encode_kbps,
            link_budget_kbps);
        // E4: from now on the session is held, so a node that restarts must get
        // its configuration back without the operator doing anything.
        ensure_hosted_watchdog();
        if (!outcome.reported) {
          transport_log("Bridge report failed: " + outcome.error + "\n");
        }
        if (!outcome.warning.empty()) {
          transport_log("Bridge: " + outcome.warning + "\n");
          if (ctx.ui != nullptr) {
            ctx.ui->set_bridge_message(outcome.warning, true);
          }
        }
      }));
}

static void run()
{
  // A ramp still running owns the transporter: abort and join it before
  // run_loop() builds the sender the stream uses. ui.cpp's start() released the
  // event loop's lock for this call, so the join cannot deadlock against the
  // probe's own UI updates.
  stop_upload_probe();

  // Stated before anything opens: a measurement under the encode rate is not a
  // reason to refuse the Start, but the operator is never left to discover it.
  warn_upload_below_payload();

  // No join while the UI thread holds the UI lock: the preview worker reports
  // through encode_log(), which takes it, so a join taken under the lock
  // deadlocks the application. ui.cpp's start() releases the event loop's lock
  // around this call and reclaims it afterwards, so the join below runs
  // unlocked.
  //
  // The teardown itself is required, not cosmetic: preview and encode each
  // create their own ndisrc on the same NDI source; running both contends for
  // the receiver and the encode pipeline's ndisrc gets no video frames --
  // mpegtsmux then emits only PSI (PAT/PMT) and the encoder appears to send
  // nothing while the preview keeps working. Free the source before opening the
  // encode pipeline.
  ctx.lib.preview_running = false;
  if (ctx.lib.preview_thread.joinable()) {
    ctx.lib.preview_thread.join();
  }

  g_encode_worker_done = false;
  ctx.lib.threads.emplace_back(
      []
      {
        run_loop();
        g_encode_worker_done.store(true, std::memory_order_release);
      });
}

// How long the sender thread is given to leave its loop once it is told to
// stop. Past this the stop is a failure, not a slow success: the caller's next
// step is to deallocate the session this sender is writing to, and doing that
// underneath a loop that may still be sending is the one thing that must never
// happen.
constexpr auto encode_stop_deadline = std::chrono::milliseconds(5000);

// Stops the encode and waits for its worker. Every caller that tears down what
// the sender owns (the End Session action, Stop Encode) goes through this, so
// the "sender is down" precondition has exactly one implementation.
//
// The wait is bounded by encode_stop_deadline rather than a join, and the
// encoder's own teardown (stop_encode_thread(), which joins its pipeline
// threads) runs only after the sender loop has left. `timed_out` therefore
// means the sender may still be writing and nothing downstream may be touched.
static auto stop_encode_and_join() -> end_session_flow::stop_outcome
{
  const bool was_running = !ctx.lib.threads.empty();
  ctx.lib.is_running = false;
  // Silence the sender's callbacks (fast atomic stores — safe from any
  // thread). We do NOT destroy the transporter here: rist_destroy() must not
  // run while the UI thread joins run_loop (librist's stats callback takes the
  // UI lock and would deadlock). It is destroyed at the next Start or at exit.
  if (ctx.transporter) {
    ctx.transporter->set_statistics_callback(nullptr);
    ctx.transporter->set_oob_callback(nullptr);
  }
  close_link_samples();
  if (!was_running) {
    return end_session_flow::stop_outcome::nothing_running;
  }

  const auto deadline = std::chrono::steady_clock::now() + encode_stop_deadline;
  while (!g_encode_worker_done.load(std::memory_order_acquire)
         && std::chrono::steady_clock::now() < deadline)
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  if (!g_encode_worker_done.load(std::memory_order_acquire)) {
    return end_session_flow::stop_outcome::timed_out;
  }

  auto encoder = ctx.lib.encoder_ptr.exchange(nullptr);
  if (encoder) {
    encoder->stop_encode_thread();
  }
  for (auto& t : ctx.lib.threads) {
    if (t.joinable()) {
      t.join();
    }
  }
  ctx.lib.threads.clear();
  g_encode_worker_done = false;
  return end_session_flow::stop_outcome::stopped;
}

static auto stop() -> bool
{
  ctx.lib.is_running = false;
  // A ramp still in flight cannot outlive the stream it gave way to.
  stop_upload_probe();
  bool timed_out = false;
  if (stop_encode_and_join() == end_session_flow::stop_outcome::timed_out) {
    timed_out = true;
    // Stop Encode is the operator's own teardown, so it says what did not
    // happen rather than pretending the feed is down.
    encode_log(std::format(
        "\n*** Stop Encode: the sender did not stop within {} s and may still "
        "be sending. The session is still held; try Stop again. ***\n",
        encode_stop_deadline.count() / 1000));
  }

  // The hosted session is NOT released here. Stop Encode ends the feed, not the
  // session: the receiver goes on its standby slate, the operator can start the
  // feed again on the same allocation, and the portal keeps billing until the
  // session is ended on purpose. Ending it is an explicit action -- the End
  // Session button -- never a side effect of stopping the encoder, which is how
  // a Stop used to close a session and force a fresh allocate.
  if (const std::optional<hosted_session> held =
          settings::load_hosted_session();
      held.has_value())
  {
    const std::string text = "Session " + held->session_id
        + " held - the node is on standby. End Session to close it.";
    transport_log(text + "\n");
    if (ctx.ui != nullptr) {
      ctx.ui->set_hosted_session_held(true);
      ctx.ui->set_hosted_state(text, false);
    }
    // E4: the node is on the slate now, so the poll has to be running to notice
    // a node that restarts while nobody is sending.
    ensure_hosted_watchdog();
  }
  return !timed_out;
}

// The lifecycle core::session drives: run() and stop() above stay the one
// implementation of starting and stopping the sender.
class app_session_host final : public core::session_host
{
public:
  auto start() -> bool override
  {
    g_encode_failed.store(false, std::memory_order_release);
    ::run();
    return true;
  }

  auto stop() -> bool override
  {
    g_stop_in_flight.store(true, std::memory_order_release);
    const bool stopped = ::stop();
    g_stop_in_flight.store(false, std::memory_order_release);
    return stopped;
  }

  [[nodiscard]] auto state() const -> core::session_state override
  {
    core::session_probe probe;
    probe.running = ctx.lib.is_running.load(std::memory_order_acquire);
    probe.stopping = g_stop_in_flight.load(std::memory_order_acquire);
    if (g_encode_failed.load(std::memory_order_acquire)) {
      probe.encode = core::encode_phase::failed;
    } else if (const auto encoder = ctx.lib.encoder_ptr.load()) {
      switch (encoder->state.load(std::memory_order_relaxed)) {
        case encode_state::starting:
          probe.encode = core::encode_phase::starting;
          break;
        case encode_state::streaming:
          probe.encode = core::encode_phase::streaming;
          break;
        case encode_state::failed:
          probe.encode = core::encode_phase::failed;
          break;
        case encode_state::idle:
          break;
      }
    }
    return core::session_state_from(probe);
  }

  void set_bitrate(int kbps) override
  {
    if (const auto encoder = ctx.lib.encoder_ptr.load()) {
      encoder->set_encode_bitrate(kbps);
    }
  }
};

static app_session_host g_host;

// Built in main() before the UI: Start and Stop reach the lifecycle through
// here.
static std::unique_ptr<core::session> g_session;

// The one table: the session binds three verbs, bind_app_verbs() thirteen.
static core::command_table g_commands;

namespace
{
// The app's own start, so uptime_s measures the encoder and not the session.
const auto g_process_started = std::chrono::steady_clock::now();

auto link_state_of(core::session_state state) -> core::link_state
{
  switch (state) {
    case core::session_state::starting:
      return core::link_state::starting;
    case core::session_state::streaming:
      return core::link_state::streaming;
    case core::session_state::stopping:
      // Still on the wire while it drains.
      return core::link_state::streaming;
    case core::session_state::failed:
      return core::link_state::failed;
    case core::session_state::idle:
      break;
  }
  return core::link_state::idle;
}

auto input_summary_now() -> std::string
{
  const input_config& input = ctx.lib.input_cfg;
  switch (input.selected_input_mode) {
    case input_mode::mpegts:
      return "MPEG-TS · port " + input.listen_port;
    case input_mode::raw_local:
      return "OBS raw · port " + input.listen_port;
    case input_mode::sdp:
      return "SDP · " + input.selected_input;
    case input_mode::ndi:
      return "NDI · " + input.selected_input;
    case input_mode::jpegxs_capture:
      return "JPEG XS · " + input.capture_name;
    case input_mode::testsrc:
      return "Test source";
    case input_mode::none:
      break;
  }
  return {};
}
}  // namespace

// The document's half that is not a RIST counter: what the app already holds.
static auto status_context(const source_geometry& geometry)
    -> core::collect_context
{
  core::collect_context out;
  out.encoder_name = ctx.lib.encoder_name;
  out.state = link_state_of(g_host.state());
  out.input_summary = input_summary_now();
  out.width = geometry.width;
  out.height = geometry.height;
  out.fps = geometry.fps;
  out.encode_kbps_target =
      ctx.lib.encode_cfg.bitrate.load(std::memory_order_relaxed);
  out.rate_owner =
      ctx.lib.encode_cfg.scaling_source.load(std::memory_order_relaxed)
          == bitrate_source::remote_oob
      ? "remote_oob"
      : "local";
  if (const auto measured = sizing_upload_kbps(current_session_is_bridged())) {
    const int headroom =
        *measured - rist_stream_rate_kbps(out.encode_kbps_target);
    out.uplink_headroom_kbps = headroom > 0 ? headroom : 0;
  }
  if (const std::optional<hosted_session> held =
          settings::load_hosted_session();
      held.has_value())
  {
    out.session_id = held->session_id;
    out.session_state = held->state;
    out.destination_from_backplane = !held->encoder_target.empty()
        && held->encoder_target == ctx.lib.output_cfg.address;
  }
  out.destination = ctx.lib.output_cfg.address;
  out.psk_state = ctx.lib.output_cfg.psk.empty() ? "not set" : "set";
  out.bridge_present = !ctx.lib.bridge_ctl.bridge_uid.empty()
      || !ctx.lib.bridge_ctl.address.empty();
  out.uptime_s = static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::seconds>(
          std::chrono::steady_clock::now() - g_process_started)
          .count());
  return out;
}

static void start_session()
{
  if (g_session != nullptr) {
    g_session->start();
  }
}

static void stop_session()
{
  if (g_session != nullptr) {
    g_session->stop();
  }
}

// ---------------------------------------------------------------------------
// E3: reattach to the session this encoder allocated before it restarted.
//
// A crash, a service restart or a power cut with a session held used to leave
// the encoder with no idea what it had: the old code DEALLOCATED it at launch,
// which threw away a session the operator had configured and was paying for.
// The session id is on disk, so the encoder asks the portal what became of it
// and acts on the answer:
//
//   allocated/running -> restore the destination and re-post the stored /start
//                        body (a recreated node container has its config back)
//   ended, or 404     -> drop the file: there is nothing left to hold
//   no answer / 5xx   -> keep the file, say "reconnect pending", retry with
//                        exponential backoff (5 s doubling to a 60 s cap, with
//                        jitter) for up to five minutes, then give up and KEEP
//                        the file so the next launch tries again
//   refused token     -> keep the file and say so: retrying would only produce
//                        five minutes of 401s, and the session may be live
//
// It never allocates. A new allocation is a new session id, and the video the
// operator is paying for is the one on the old id.
// ---------------------------------------------------------------------------
namespace
{
constexpr int kReattachBaseDelaySeconds = 5;
constexpr int kReattachMaxDelaySeconds = 60;
constexpr int kReattachGiveUpAfterSeconds = 300;  // five minutes
}  // namespace

static void hosted_reattach()
{
  const std::optional<hosted_session> persisted =
      settings::load_hosted_session();
  if (!persisted.has_value()) {
    return;  // nothing was held
  }
  const std::string session_id = persisted->session_id;
  const hosted_config hosted = ctx.lib.hosted;

  if (hosted.backplane_url.empty() || hosted.device_token.empty()) {
    // Without a device token the portal cannot be asked, so nothing is
    // guessed at: the file stays (the session may well be live and billable)
    // and the operator is told what is missing.
    transport_log("A hosted session (" + session_id
                  + ") was held but this encoder is not signed in; the session "
                    "is left untouched. Sign in and press Allocate, or End "
                    "Session to close it.\n");
    if (ctx.ui != nullptr) {
      ctx.ui->set_hosted_session_held(true);
      ctx.ui->set_hosted_state(
          "Session " + session_id + " held - sign in to reattach", true);
    }
    return;
  }

  if (ctx.ui != nullptr) {
    ctx.ui->set_hosted_state("Reattaching to " + session_id + "...", false);
  }

  backplane_client backplane(
      hosted.backplane_url,
      hosted.device_token,
      make_httplib_transport(hosted.backplane_url, hosted.device_token));

  reattach_backoff backoff(
      {kReattachBaseDelaySeconds, kReattachMaxDelaySeconds, 0.2});
  int waited = 0;
  bool announced = false;
  // The interval the last "still reconnecting" line reported. The loop logs on
  // each new interval, not on each attempt: a line per attempt is a log flood
  // written to the node that is already saturated.
  int logged_interval = kReattachBaseDelaySeconds;
  while (!g_shutdown.load(std::memory_order_acquire)) {
    const session_fetch_result fetched = backplane.get_session(session_id);
    const reattach_action action =
        decide_reattach(fetched.probe, fetched.state);
    if (action != reattach_action::retry) {
      // The portal answered -- found, gone or refused -- so the next failure
      // (if any) starts from the base interval, not from the ceiling this run
      // had climbed to.
      backoff.reset();
    }
    switch (action) {
      case reattach_action::reattach: {
        // The portal may restate the URLs; the show-once secrets are only on
        // disk, so the two are merged rather than replaced.
        const hosted_session session =
            merge_session(*persisted, fetched.session);
        // Written before use: if this process dies on the way to re-posting
        // /start, the next launch must still know the session it holds.
        settings::save_hosted_session(session);

        if (ctx.ui != nullptr) {
          // The destination the operator lost with the restart: without it the
          // next Start Encode has nowhere to send.
          ctx.ui->set_encoder_target(session.rist_url);
          // The key comes back with the session, and only on a direct leg (a
          // bridged session's LAN hop is clear by design). A direct
          // allocation still carries bridge_present: the portal answered the
          // bridge question with a present-but-null bridge, so "bridged" is
          // decided by the uid, not by the field's presence.
          if (!session.is_bridged()) {
            ctx.ui->set_session_psk(session.psk, session.psk_aes);
            if (session.psk.empty()) {
              transport_log(
                  "Reattached to " + session.session_id
                  + " with no session key. A receiver that expects encrypted "
                    "ingest will drop a clear leg.\n");
            }
          }
          ctx.ui->set_hosted_session_held(true);
          ctx.ui->set_hosted_state("Reattached to " + session.session_id,
                                   false);
        }
        transport_log("Reattached to " + session.session_id + " ("
                      + (fetched.state.empty() ? std::string {"state unknown"}
                                               : fetched.state)
                      + ") - the session survived the restart.\n");
        // Re-assert the receiver's configuration: a node whose container was
        // recreated comes back with no outputs and no slate. /start is
        // idempotent on an identical body, so a node that did not restart just
        // ignores it.
        repost_stored_start(session);
        ensure_hosted_watchdog();
        return;
      }

      case reattach_action::clear_session:
        // The portal no longer has a session to hold: 404 or an ended state.
        // Dropping the file is the honest outcome -- there is nothing to
        // deallocate and nothing to reattach to.
        settings::clear_hosted_session();
        transport_log("Hosted: previous session " + session_id
                      + " had ended; cleared it.\n");
        if (ctx.ui != nullptr) {
          ctx.ui->set_hosted_session_held(false);
          ctx.ui->set_encoder_target(std::string {});
          ctx.ui->set_hosted_state(
              "Previous session had ended - allocate a new one", false);
        }
        return;

      case reattach_action::keep_report:
        // Not a transient condition: a refused token, or a state this build
        // does not understand. Keep the file, because a billable session may
        // still be behind it, and hand the decision to the operator.
        transport_log("Hosted: could not reattach to " + session_id + " ("
                      + (fetched.error.empty() ? "no reason reported"
                                               : fetched.error)
                      + "); the session record is kept.\n");
        if (ctx.ui != nullptr) {
          ctx.ui->set_hosted_session_held(true);
          ctx.ui->set_hosted_state("Reattach needs attention: " + fetched.error,
                                   true);
        }
        return;

      case reattach_action::retry:
        break;
    }

    const int delay = backoff.next_delay_seconds();
    if (!announced) {
      transport_log("Hosted: reconnect pending for session " + session_id + " ("
                    + fetched.error + "); retrying with backoff from "
                    + std::to_string(kReattachBaseDelaySeconds) + " s to "
                    + std::to_string(kReattachMaxDelaySeconds)
                    + " s for up to five minutes.\n");
      if (ctx.ui != nullptr) {
        ctx.ui->set_hosted_session_held(true);
        ctx.ui->set_hosted_state("Reconnect pending - " + session_id, false);
      }
      announced = true;
    }
    // Reported on the unjittered interval: the jitter would otherwise make
    // every attempt at the cap look like a new interval and log anyway.
    if (backoff.last_nominal_seconds() != logged_interval) {
      logged_interval = backoff.last_nominal_seconds();
      transport_log("Hosted: still reconnecting to " + session_id
                    + "; next try in " + std::to_string(delay) + " s.\n");
    }
    // Checked against the wait that is about to happen, so the whole retry run
    // stays inside the five minutes the operator was told.
    if (waited + delay > kReattachGiveUpAfterSeconds) {
      // Give up trying, but keep the record: the session is still the
      // operator's, and the next launch is another chance to reattach.
      transport_log("Hosted: giving up reattaching to " + session_id + " after "
                    + std::to_string(kReattachGiveUpAfterSeconds)
                    + " s of retrying; the session record is kept.\n");
      if (ctx.ui != nullptr) {
        ctx.ui->set_hosted_state(
            "Reattach gave up - " + session_id + " is still recorded", true);
      }
      return;
    }
    if (!interruptible_sleep(delay)) {
      return;  // the app is exiting
    }
    waited += delay;
  }
}

// The deallocate itself, and everything the caller does with its answer.
// Split out because End Session reaches it as the LAST step of one fixed order
// (end_session_flow::run): the encode is stopped and joined, the ramp is
// cancelled and joined, and only then does this run.
static void deallocate_held_session(const hosted_config& hosted,
                                    const std::string& session_id)
{
  backplane_client backplane(
      hosted.backplane_url,
      hosted.device_token,
      make_httplib_transport(hosted.backplane_url, hosted.device_token));
  std::string err;
  if (backplane.deallocate(session_id, err)) {
    settings::clear_hosted_session();
    // E4: nothing is held any more, so the poll has nothing to watch.
    stop_hosted_watchdog();
    transport_log("Session " + session_id + " ended.\n");
    if (ctx.ui != nullptr) {
      ctx.ui->set_hosted_session_held(false);
      // The allocation's key died with the session: leaving it armed would key
      // a later Start to an address the portal no longer serves.
      ctx.ui->set_session_psk(std::string {}, 0);
      ctx.ui->set_hosted_state("Session ended", false);
    }
    return;
  }
  // Kept, deliberately: the portal still considers this billed.
  transport_log("Ending session " + session_id + " failed: " + err
                + " - the session is still held.\n");
  if (ctx.ui != nullptr) {
    ctx.ui->set_hosted_state(
        "End session failed: " + err + " - the session is still held", true);
  }
}

// The End Session action (E2): one operator action that closes the session the
// encoder holds, whether or not a feed is running. Deallocate the session and
// clear the file ONLY on a 2xx: a deallocate that reports success without the
// portal having accepted it would silently leave a billable session running, so
// a failure KEEPS the file and says so. The operator can retry, and the next
// launch's cleanup still finds it.
//
// Ending a session that is being streamed stops the stream, in one fixed order
// (end_session_flow::run) because a receiver torn down under a live sender is
// the failure this whole action exists to avoid:
//
//   1. stop the encode and join its worker,
//   2. cancel the uplink ramp and join it,
//   3. deallocate.
//
// A stop that does not complete -- the sender loop missed its deadline, or its
// teardown failed -- abandons the action before step 2 and leaves the session
// held, because the operator can retry a stop but cannot clean up a session
// that was deallocated while a sender was still writing to it.
//
// All of it blocks (joins, HTTP), so -- like every other hosted action -- it
// runs on a tracked background thread; the UI is only ever touched through the
// thread-safe setters. The joins live on that worker too: the sender and the
// ramp both report through setters that take the FLTK lock, so joining either
// from the UI thread would wait on itself.
static void hosted_end_session()
{
  const std::optional<hosted_session> held = settings::load_hosted_session();
  if (!held.has_value()) {
    if (ctx.ui != nullptr) {
      ctx.ui->set_hosted_state("No session is held.", true);
    }
    return;
  }
  const std::string session_id = held->session_id;
  const hosted_config hosted = ctx.lib.hosted;
  if (hosted.backplane_url.empty() || hosted.device_token.empty()) {
    // Without the credentials the deallocate cannot be attempted at all. The
    // file stays: a sign-out must not turn into an orphaned billable session.
    if (ctx.ui != nullptr) {
      ctx.ui->set_hosted_state(
          "Cannot end session " + session_id + ": sign in first.", true);
    }
    return;
  }
  if (ctx.ui != nullptr) {
    ctx.ui->set_hosted_state("Ending session " + session_id + "...", false);
  }

  track_control_thread(std::thread(
      [hosted, session_id]
      {
        const end_session_flow::result outcome = end_session_flow::run(
            []
            {
              const auto stopped = stop_encode_and_join();
              if (stopped == end_session_flow::stop_outcome::stopped
                  && ctx.ui != nullptr) {
                // The stream is down, so the pair is presented as stopped
                // before the deallocate goes out: the screen matches the
                // sender from this point, not after the HTTP round trip.
                ctx.ui->set_stream_stopped();
              }
              return stopped;
            },
            []
            {
              // Cancel and JOIN the ramp before anything it writes to is
              // destroyed (probe_lifecycle's rule). The join is on this worker,
              // never the UI thread.
              const bool was_running = g_probe.running();
              g_probe.stop();
              return was_running;
            },
            [&hosted, &session_id]
            { deallocate_held_session(hosted, session_id); });

        if (!end_session_flow::stop_completed(outcome.stop)) {
          // Refused, by design: the session is still held and still billed, and
          // the button is handed back so the operator can stop the sender and
          // press it again.
          transport_log("End Session aborted for session " + session_id + ": "
                        + end_session_flow::stop_failure_text(outcome.stop)
                        + ". The session is still held and nothing was "
                          "deallocated.\n");
          if (ctx.ui != nullptr) {
            ctx.ui->set_hosted_state(
                "End session aborted: the stream did not stop - end it again "
                "once it has.",
                true);
            ctx.ui->set_hosted_session_held(true);
          }
          return;
        }
        if (outcome.probe_cancelled) {
          // A ramp that stopped short yields no figure (upload_probe::select),
          // so the operator is told the measurement was abandoned rather than
          // left to read the pane as "measured".
          transport_log("Uplink probe: cancelled - session " + session_id
                        + " was ended while the ramp was running; a partial "
                          "ramp yields no figure.\n");
        }
      }));
}

// A held session states the topology its destination belongs to. With no
// session, the address the operator typed is the leg the encoder sends on.
static bool current_session_is_bridged()
{
  const std::optional<hosted_session> held = settings::load_hosted_session();
  return held.has_value() && held->is_bridged();
}

// A bridged session is sized from the LAN interface that reaches the bridge, so
// the ceiling follows the link rather than the stream. 0 leaves the flat
// ceiling in place when the route does not resolve.
static int bridged_interface_mbps()
{
  return net::link_speed_for_destination(ctx.lib.output_cfg.host,
                                         ctx.lib.output_cfg.port);
}

// A direct leg measured below the encode rate has no retransmission budget:
// libRIST spends the ceiling on the payload and stops retransmitting, so loss
// reaches the receiver uncorrected and the stats read "Retransmitted 0" like a
// clean link. That silent degradation is what this states before Start.
static void warn_upload_below_payload()
{
  if (current_session_is_bridged()) {
    return;
  }
  const upload_measurement measured = upload_measurement_now();
  if (!measured.valid() || measured.destination != ctx.lib.output_cfg.address) {
    return;
  }
  const int payload_kbps =
      ctx.lib.encode_cfg.bitrate.load(std::memory_order_relaxed);
  if (measured.kbps >= payload_kbps) {
    return;
  }
  const std::string text = std::format(
      "\n*** The measured uplink ({} kbps) is below the {} kbps encode rate. "
      "***\n"
      "*** This stream cannot be carried reliably at that rate: the link has "
      "no room for retransmission, so packet loss will reach the receiver "
      "uncorrected. ***\n"
      "*** Lower the encode bitrate to {} kbps or less, or measure the uplink "
      "again. ***\n",
      measured.kbps,
      payload_kbps,
      measured.kbps);
  transport_log(text);
  encode_log(text);
  if (ctx.ui != nullptr) {
    ctx.ui->set_upload_calibration(
        std::format("{} kbps - below the {} kbps encode rate",
                    measured.kbps,
                    payload_kbps),
        true);
  }
}

static bool run_transport()
{
  // The address is the operator's single statement of the destination and the
  // only value on screen, so host/port are re-derived from it on every start.
  // A persisted pair written by an older parse (or a field edited without the
  // callback firing) then cannot point the sender somewhere the UI does not
  // name -- which is how a stream reported packets while the wire carried
  // keepalives to an address nothing answered on.
  if (!ctx.lib.output_cfg.address.empty()) {
    auto [host, port] = parse_address(ctx.lib.output_cfg.address);
    ctx.lib.output_cfg.host = host;
    ctx.lib.output_cfg.port = port;
    transport_log(std::format("[rist] destination {}:{}\n", host, port));
  }
  // A missing or wildcard destination is refused before the sender exists: it
  // used to fall back to 127.0.0.1 and send the stream to this host, which
  // looks like a working pipeline and carries media nowhere.
  const std::string& host = ctx.lib.output_cfg.host;
  if (host.empty() || host == "0.0.0.0" || host == "::" || host == "[::]") {
    // No destination is not a start that quietly goes nowhere: the operator
    // allocated a session, or typed an address, or there is nothing to send to.
    encode_log(
        "Start refused: no RIST destination. Allocate a hosted session, or "
        "enter a RIST address, then start again.\n");
    return false;
  }
  // The ceiling sizes the recovery ring and funds retransmission; it is not the
  // payload rate. Bridged: the WAN budget lives on the bridge's leg. Direct:
  // this encoder's leg is the WAN, so the ceiling follows the payload. Either
  // way it is above the payload, so a saved 6000 default cannot leave the ring
  // with no retransmission budget.
  const int payload_kbps =
      ctx.lib.encode_cfg.bitrate.load(std::memory_order_relaxed);
  const std::optional<int> measured_upload =
      sizing_upload_kbps(current_session_is_bridged());
  ctx.lib.output_cfg.bandwidth = rist_bandwidth_kbps(
      payload_kbps,
      measured_upload,
      current_session_is_bridged(),
      current_session_is_bridged() ? bridged_interface_mbps() : 0);
  // State the figure on screen: the ceiling is otherwise invisible, and the
  // only 6000 in the chain is the saved default, so an operator seeing RIST
  // complain about it has no way to tell which side set it.
  transport_log(
      std::format("[rist] ceiling {} kbps for {} kbps video ({} kbps "
                  "retransmission budget)\n",
                  ctx.lib.output_cfg.bandwidth,
                  payload_kbps,
                  ctx.lib.output_cfg.bandwidth - payload_kbps));
  // Only when the measurement set the ceiling. Below the stream rate the
  // payload floor overrides it, and naming the measurement there misreports
  // what produced the figure.
  if (measured_upload.has_value()
      && *measured_upload == ctx.lib.output_cfg.bandwidth)
  {
    transport_log(std::format(
        "[rist] the ceiling follows the measured uplink of {} kbps\n",
        *measured_upload));
  }
  ctx.transporter = std::make_unique<transport>();
  ctx.transporter->set_log_callback(&rist_log_cb);
  ctx.transporter->set_statistics_callback(&rist_stats_cb);
  ctx.transporter->set_oob_callback(&rist_oob_cb);
  const bool bridged = current_session_is_bridged();
  if (bridged && !ctx.lib.output_cfg.uplinks.empty()) {
    transport_log(std::format(
        "[bond] bridged session: {} configured uplink(s) ignored, the router "
        "does the bonding and this encoder sends one link\n",
        ctx.lib.output_cfg.uplinks.size()));
  }
  if (!ctx.transporter->setup_rist_sender(ctx.lib.output_cfg, bridged)) {
    // The transport already stated the reason in the transport pane; the
    // encode pane says the Start did not happen, in the one place the operator
    // looks after pressing the button.
    encode_log(
        "Start refused: the session's encryption settings cannot be applied "
        "by this build. See the transport log.\n");
    return false;
  }
  // Telemetry follows the sender: samples begin with this flow and end with it.
  open_link_samples();
  return true;
}

// Persist the current Encode / Output / Receiver / Input configuration. Wired
// to the "Save Settings" button and also invoked once on clean exit so the
// last-used values are remembered without an explicit click.
static void save_settings()
{
  if (save_settings_to_disk()) {
    transport_log("Settings saved to " + settings::settings_file_path().string()
                  + "\n");
  } else {
    transport_log("Failed to save settings.\n");
  }
}

static void scaling_source_changed()
{
  std::lock_guard<std::mutex> guard(ctx.lib.stats.mutex);
  ctx.lib.stats.previous_quality = 0.0;
  ctx.lib.stats.current_bitrate =
      ctx.lib.encode_cfg.bitrate.load(std::memory_order_relaxed);
}

static void run_preview_pipeline(const std::string& pipeline_str)
{
  auto* pipeline = gst_parse_launch(pipeline_str.c_str(), nullptr);
  if (pipeline == nullptr) {
    ctx.lib.preview_running = false;
    return;
  }

  auto* bus = gst_element_get_bus(pipeline);
  gst_element_set_state(pipeline, GST_STATE_PLAYING);

  // preview_running is set true by the launcher on the main thread BEFORE this
  // worker starts; the worker must only ever clear it. Writing true here would
  // clobber a concurrent cancel (preview_running=false; join()) issued before
  // the OS scheduled this thread, leaving the loop spinning forever on a live
  // source and blocking the joiner — see start_preview_thread.
  bool done = false;
  while (!done && ctx.lib.preview_running.load(std::memory_order_acquire)) {
    auto* msg = gst_bus_timed_pop_filtered(
        bus,
        static_cast<GstClockTime>(100 * GST_MSECOND),
        static_cast<GstMessageType>(GST_MESSAGE_ERROR | GST_MESSAGE_EOS));
    if (msg == nullptr) {
      continue;
    }
    switch (GST_MESSAGE_TYPE(msg)) {
      case GST_MESSAGE_ERROR: {
        GError* err = nullptr;
        gchar* debug_info = nullptr;
        gst_message_parse_error(msg, &err, &debug_info);
        encode_log(std::format("Preview error: {}\n", err->message));
        g_clear_error(&err);
        g_free(debug_info);
        break;
      }
      case GST_MESSAGE_EOS:
        encode_log("Preview ended.\n");
        break;
      default:
        break;
    }
    gst_message_unref(msg);
    done = true;
  }

  gst_object_unref(bus);
  gst_element_set_state(pipeline, GST_STATE_NULL);
  gst_object_unref(pipeline);
  ctx.lib.preview_running = false;
}

// Run a blocking preview pipeline on a dedicated thread so the UI thread keeps
// dispatching events. Called from the UI button callback; a synchronous
// run_preview_pipeline() here would block the run loop and freeze the whole UI
// until the preview window closes.
static void start_preview_thread(std::string pipeline_str)
{
  if (ctx.lib.preview_thread.joinable()) {
    if (ctx.lib.preview_running.load(std::memory_order_acquire)) {
      return;  // preview still running; leave it rather than blocking the UI
    }
    ctx.lib.preview_thread.join();  // thread finished its cleanup; quick join
  }
  ctx.lib.preview_running = true;
  ctx.lib.preview_thread = std::thread([pipeline_str = std::move(pipeline_str)]
                                       { run_preview_pipeline(pipeline_str); });
}

// Preview the OBS raw ingest. Deliberately the SAME reader the encode path
// uses, fed into a display pipeline instead of the encoder: the preview opens
// the same listen port and decodes the same wire, so it answers the question
// the operator actually has -- is OBS reaching this box, and is it sending
// something usable -- before anything goes live. A preview built from a second
// implementation would answer a different question.
static void run_raw_preview(std::uint16_t port)
{
  GError* error = nullptr;
  // A preview must never be able to stall the ingest. The reader pushes both
  // streams from one thread, so anything that blocks a push stops the socket
  // being drained -- and OBS gives up after 90 frames ("peer unreachable"),
  // which reads as a frozen preview. Hence: a queue that can DROP
  // (leaky=downstream, and the reader in push_mode::drop so a refused push is
  // counted rather than ending the connection) and a sink that renders as
  // frames arrive (sync=false), instead of a clock-synced sink applying
  // back-pressure through the appsrc. The video queue's byte cap is only a
  // placeholder until the caps arrive: the reader restates it as a frame count
  // of the negotiated size (raw_local_input::read_stream_header).
  const std::string preview_pipeline =
      appsrc_policy::preview_video_src()
      + " ! queue max-size-buffers=4 max-size-bytes=0 max-size-time=0 "
        "leaky=downstream ! videoconvert ! autovideosink sync=false "
      + appsrc_policy::preview_audio_src()
      + " ! queue max-size-buffers=16 max-size-bytes=0 max-size-time=0 "
        "leaky=downstream ! audioconvert ! autoaudiosink sync=false";
  auto* pipeline = gst_parse_launch(preview_pipeline.c_str(), &error);
  if (pipeline == nullptr) {
    encode_log(std::format("Preview: could not build the pipeline: {}\n",
                           error != nullptr ? error->message : "unknown"));
    g_clear_error(&error);
    ctx.lib.preview_running = false;
    return;
  }

  auto* video_src = gst_bin_get_by_name(GST_BIN(pipeline), "rawvideo");
  auto* audio_src = gst_bin_get_by_name(GST_BIN(pipeline), "rawaudio");
  auto* bus = gst_element_get_bus(pipeline);
  gst_element_set_state(pipeline, GST_STATE_PLAYING);

  // No format verdict here: a preview shows what arrives, it does not police
  // what the selected codec and destinations could carry. That decision belongs
  // to the encode path, and passing it twice would be two policies to keep
  // true.
  //
  // push_mode::drop: a full preview queue costs the frame, never the socket.
  // Under backpressure the push would block the reader -- which is the thread
  // draining the OBS connection -- and OBS treats that stall as a dead peer.
  raw_local_input reader(video_src,
                         audio_src,
                         port,
                         &encode_log,
                         {},
                         &input_status,
                         push_mode::drop);
  reader.start();

  // preview_running is set true by the launcher on the main thread BEFORE this
  // worker starts; the worker must only ever clear it. Writing true here would
  // clobber a concurrent cancel issued before the OS scheduled this thread,
  // leaving the loop spinning on a live listener and blocking the joiner -- the
  // same contract as run_preview_pipeline.
  while (ctx.lib.preview_running.load(std::memory_order_acquire)) {
    auto* msg = gst_bus_timed_pop_filtered(
        bus,
        static_cast<GstClockTime>(100 * GST_MSECOND),
        static_cast<GstMessageType>(GST_MESSAGE_ERROR | GST_MESSAGE_EOS));
    if (msg == nullptr) {
      continue;  // OBS attaching and detaching is not a reason to end a preview
    }
    if (GST_MESSAGE_TYPE(msg) == GST_MESSAGE_ERROR) {
      GError* err = nullptr;
      gchar* debug_info = nullptr;
      gst_message_parse_error(msg, &err, &debug_info);
      encode_log(std::format("Preview error: {}\n", err->message));
      g_clear_error(&err);
      g_free(debug_info);
    } else {
      encode_log("Preview ended.\n");
    }
    gst_message_unref(msg);
    break;
  }

  // The reader goes down before the pipeline does: it is still pushing into
  // these appsrcs until it has joined.
  reader.stop();
  gst_element_set_state(pipeline, GST_STATE_NULL);
  gst_object_unref(bus);
  if (video_src != nullptr) {
    gst_object_unref(video_src);
  }
  if (audio_src != nullptr) {
    gst_object_unref(audio_src);
  }
  gst_object_unref(pipeline);
  ctx.lib.preview_running = false;
}

static void preview_input()
{
  switch (ctx.lib.input_cfg.selected_input_mode) {
    case input_mode::testsrc: {
      start_preview_thread(
          "videotestsrc is-live=true pattern=smpte ! videoconvert ! "
          "autovideosink  audiotestsrc is-live=true wave=sine ! audioconvert "
          "! autoaudiosink");
      break;
    }

    case input_mode::mpegts: {
      auto port = ctx.lib.input_cfg.selected_input;
      start_preview_thread(
          std::format("udpsrc port={} caps=video/mpegts,systemstream=true ! "
                      "tsdemux name=d ! d.video ! queue ! "
                      "videoconvert ! autovideosink d.audio ! queue ! "
                      "audioconvert ! autoaudiosink",
                      port));
      break;
    }

    case input_mode::sdp: {
      auto* const sdp =
          "v=0\n"
          "o=- 1443716955 1443716955 IN IP4 127.0.0.1\n"
          "s=st2110 stream\n"
          "t=0 0\n"
          "a=recvonly\n"
          "\n"
          "m=video 20000 RTP/AVP 102\n"
          "c=IN IP4 127.0.0.1/8\n"
          "a=rtpmap:102 raw/90000\n"
          "a=fmtp:102 sampling=YCbCr-4:2:2; width=1920; height=1080; "
          "exactframerate=30000/1000; depth=10; TCS=SDR; colorimetry=BT709; "
          "PM=2110GPM; SSN=ST2110-20:2017; TP=2110TPN;\n"
          "a=mediaclk:direct=0\n"
          "a=ts-refclk:ptp=IEEE1588-2008:00-02-c5-ff-fe-21-60-5c:127\n";
      // The temp .sdp file must outlive sdpsrc reading it, so its whole
      // lifecycle (write → run → remove) lives inside the preview thread.
      if (ctx.lib.preview_thread.joinable()) {
        if (ctx.lib.preview_running.load(std::memory_order_acquire)) {
          break;  // preview still running; leave it rather than blocking the UI
        }
        ctx.lib.preview_thread
            .join();  // thread finished its cleanup; quick join
      }
      ctx.lib.preview_running = true;
      ctx.lib.preview_thread = std::thread(
          [sdp]
          {
            auto tmp_path =
                std::filesystem::temp_directory_path() / "preview.sdp";
            std::ofstream(tmp_path) << sdp;
            run_preview_pipeline(std::format(
                "sdpsrc uri=\"file://{}\" ! rtpvrawdepay ! videoconvert ! "
                "autovideosink",
                tmp_path.string()));
            std::filesystem::remove(tmp_path);
          });
      break;
    }

    case input_mode::raw_local: {
      // A raw preview and a live encode both hold the one listen port, so this
      // is the same single-listener rule the transport enforces -- stated
      // before the press rather than discovered after it.
      if (ctx.lib.is_running) {
        encode_log(
            "Preview: the raw ingest is already listening; stop the "
            "encode first.\n");
        input_status("cannot preview - the ingest is running");
        break;
      }
      const std::uint16_t port =
          raw_local::resolve_port(ctx.lib.input_cfg.listen_port);
      // Same lifecycle as the sdp case below: join any finished thread, then
      // set the flag before the worker starts.
      if (ctx.lib.preview_thread.joinable()) {
        if (ctx.lib.preview_running.load(std::memory_order_acquire)) {
          break;  // preview still running; leave it rather than blocking the UI
        }
        ctx.lib.preview_thread.join();
      }
      ctx.lib.preview_running = true;
      ctx.lib.preview_thread = std::thread([port] { run_raw_preview(port); });
      break;
    }

    case input_mode::ndi: {
      if (ctx.ndi != nullptr) {
        ctx.ndi->preview();
      }
      break;
    }

    case input_mode::none: {
      break;
    }
  }
}

static void preview_stop()
{
  ctx.lib.preview_running = false;
  if (ctx.ndi != nullptr) {
    ctx.ndi->stop_preview();
  }
}

// Every field set: the configuration a pane's widgets are populated from.
static auto config_snapshot() -> core::config_patch
{
  core::config_patch patch;
  patch.selected_input_mode = ctx.lib.input_cfg.selected_input_mode;
  patch.selected_input = ctx.lib.input_cfg.selected_input;
  patch.listen_port = ctx.lib.input_cfg.listen_port;
  patch.mpegts_alignment =
      ctx.lib.encode_cfg.mpegts_alignment.load(std::memory_order_relaxed);
  patch.capture_address = ctx.lib.input_cfg.capture_address;
  patch.capture_name = ctx.lib.input_cfg.capture_name;
  patch.selected_codec = ctx.lib.encode_cfg.selected_codec;
  patch.selected_encoder = ctx.lib.encode_cfg.selected_encoder;
  patch.bitrate_kbps =
      ctx.lib.encode_cfg.bitrate.load(std::memory_order_relaxed);
  patch.scaling_source =
      ctx.lib.encode_cfg.scaling_source.load(std::memory_order_relaxed);
  patch.rist_address = ctx.lib.output_cfg.address;
  patch.backplane_url = ctx.lib.hosted.backplane_url;
  patch.encoder_name = ctx.lib.encoder_name;
  patch.encrypt_wan_leg = ctx.lib.bridge_ctl.encrypt_wan_leg;
  patch.bridge_address = ctx.lib.bridge_ctl.address;
  patch.bridge_listen_url = ctx.lib.bridge_ctl.listen_url;
  patch.bridge_listen_miface = ctx.lib.bridge_ctl.listen_miface;
  patch.bridge_forward_to = ctx.lib.bridge_ctl.forward_to;
  patch.bridge_interface = ctx.lib.bridge_ctl.interface_name;
  patch.uplinks.emplace();
  for (const uplink::config& u : ctx.lib.output_cfg.uplinks) {
    patch.uplinks->push_back({u.name, u.fixed_weight});
  }
  return patch;
}

static auto apply_config_patch(const std::string& text) -> bool
{
  const std::optional<core::config_patch> patch =
      core::config_patch_from_json(text);
  if (!patch.has_value() || g_session == nullptr) {
    return false;
  }
  const core::apply_result result = g_session->apply(*patch);
  // Accepted when a field landed: a patch of nothing but refusals did not.
  const bool accepted = result.changed
      || result.refused.size() < core::config_patch_field_count(*patch);
  if (accepted && ctx.ui != nullptr) {
    ctx.ui->set_config(config_snapshot());
  }
  return accepted;
}

// A verb whose action cannot fail takes whatever argument the pane sent.
template<typename F>
static auto accepts(F action) -> core::command_table::handler
{
  return [action](const std::string&)
  {
    action();
    return true;
  };
}

// The thirteen verbs the session does not own, each bound to today's action.
static void bind_app_verbs(core::command_table& table)
{
  table.bind(core::verb::save_settings, accepts(save_settings));
  table.bind(core::verb::hosted_allocate, accepts(hosted_allocate));
  table.bind(core::verb::hosted_sign_in, accepts(hosted_sign_in));
  table.bind(core::verb::hosted_sign_out, accepts(hosted_sign_out));
  table.bind(core::verb::hosted_end_session, accepts(hosted_end_session));
  table.bind(core::verb::bridge_find, accepts(bridge_find));
  table.bind(core::verb::bridge_claim, accepts(bridge_claim));
  table.bind(core::verb::bridge_apply, accepts(bridge_apply));
  table.bind(core::verb::bridge_calibrate, accepts(bridge_calibrate));
  table.bind(core::verb::calibrate_upload, accepts(calibrate_upload));
  table.bind(core::verb::preview_start, accepts(preview_input));
  table.bind(core::verb::preview_stop, accepts(preview_stop));
  table.bind(core::verb::apply_config_patch, apply_config_patch);
}

auto main(int argc, char** argv) -> int
{
  // Before anything touches GStreamer or a display: a support question starts
  // with "which build", and this has to answer on a machine where neither runs.
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--version") == 0) {
      std::printf("open-broadcast-encoder %s\n", OBC_VERSION);
      return 0;
    }
  }

#ifdef _WIN32
  // A self-contained install carries its own GStreamer beside the executable,
  // so the process states where the plugins are: a customer machine has no
  // system GStreamer, and a stale machine-wide registry must not shadow ours.
  // GStreamer resolves plugins through GST_PLUGIN_PATH_1_0, and the runtime
  // DLLs are found because they ship in the same directory as the executable.
  {
    char exe_path[MAX_PATH] {};
    if (::GetModuleFileNameA(nullptr, exe_path, MAX_PATH) != 0) {
      std::string dir {exe_path};
      const auto slash = dir.find_last_of("\\/");
      if (slash != std::string::npos) {
        dir.erase(slash);
        const std::string plugins = dir + "\\lib\\gstreamer-1.0";
        _putenv_s("GST_PLUGIN_PATH_1_0", plugins.c_str());
        const std::string registry = dir + "\\gst-registry.bin";
        _putenv_s("GST_REGISTRY", registry.c_str());
      }
    }
  }
#endif
  gst_init(&argc, &argv);

  // One probe at startup, before anything touches the NDI elements. A machine
  // without the proprietary runtime is a normal install: the app runs, the NDI
  // options group says what is missing and where to get it.
  const bool ndi_available = ndi_runtime_available();

  // Before the UI exists: its Start and Stop buttons call through this.
  g_session = std::make_unique<core::session>(ctx.lib, settings::save, &g_host);

  // One table: session verbs, app verbs, and the front end all dispatch here.
  core::command_table& table = g_commands;
  g_session->bind(table);
  bind_app_verbs(table);

  // The front end is a build choice: main only knows the interface it returns.
  auto ui = make_ui(table, [] { start_bond_calibration(); });
  ctx.ui = ui.get();
  ctx.ui->init_ui();
  ctx.ui->set_ndi_available(ndi_available);
  refresh_adapter_roster();
  if (!ndi_available) {
    ctx.ui->transport_log_append(
        "NDI runtime not installed; install it from ndi.video to enable NDI "
        "input.\n");
  }
  ctx.ndi = std::make_unique<ndi_input>(ctx.lib.input_cfg, &encode_log);
  if (ndi_available) {
    ctx.ndi->run_device_monitor();
  }
  ctx.ui->init_ui_callbacks(
      &(ctx.lib.input_cfg),
      &(ctx.lib.encode_cfg),
      &(ctx.lib.output_cfg),
      &ctx.lib.encoder_name,
      &(ctx.lib.bridge_ctl),
      &(ctx.lib.hosted),
      &start_session,
      &stop_session,
      &refresh_ndi_devices,
      // The address field only updates output_cfg here: the RIST sender is
      // (re)built at Start on the run_loop thread, never from the UI thread.
      // What changes on an edit is which measurement applies, so the probe
      // pane states that the stored figure was taken elsewhere.
      &upload_destination_changed,
      &preview_input,
      &scaling_source_changed,
      &save_settings,
      &bridge_find,
      &bridge_claim,
      &bridge_apply,
      &bridge_calibrate,
      &calibrate_upload,
      &hosted_allocate,
      &hosted_sign_in,
      &hosted_sign_out,
      &hosted_end_session,
      &refresh_capture_sources);

  // Restore persisted settings (if any) over the UI defaults set above, then
  // mirror them into the widgets so the operator sees their saved values.
  if (settings::load(ctx.lib)) {
    // Both tokens are persisted in plaintext (the settings file is 0600, the
    // same rule the receiver token follows). Register them before anything else
    // can log them so redact() masks them from the first line onward.
    if (!ctx.lib.bridge_ctl.token.empty()) {
      secrets::register_secret(ctx.lib.bridge_ctl.token);
    }
    if (!ctx.lib.hosted.device_token.empty()) {
      secrets::register_secret(ctx.lib.hosted.device_token);
    }
    ctx.ui->apply_settings(ctx.lib.input_cfg,
                           ctx.lib.encode_cfg,
                           ctx.lib.output_cfg,
                           ctx.lib.encoder_name,
                           ctx.lib.bridge_ctl,
                           ctx.lib.hosted);
  }
  // The panes state what was restored, not the built-in defaults.
  ctx.ui->set_config(config_snapshot());
  // The pane states the restored figure, or that it describes another address.
  refresh_upload_display();

  // A previous run can leave an allocation behind (a crash, a service restart,
  // a kill that beat the release). E3: do NOT hand it back -- reattach to it.
  // The session id, its RIST destination and the receiver's start body are
  // already on disk, so the only thing missing is this process's knowledge of
  // them. Deallocating here (what this used to do) threw away a session the
  // operator had configured and was being billed for.
  {
    std::error_code ec;
    if (std::filesystem::exists(settings::hosted_session_path(), ec)) {
      // The key is a secret from the moment it is on disk: register it before
      // the reattach thread can log anything near it.
      if (const std::optional<hosted_session> held =
              settings::load_hosted_session();
          held.has_value() && !held->psk.empty())
      {
        secrets::register_secret(held->psk);
        // A session key belongs to the destination it was issued for, so it is
        // armed only when the restored address IS that destination, and only
        // when the session is direct. A bridged session, or an address the
        // operator edited by hand, must stay clear.
        const std::string target = held->encoder_target.empty()
            ? held->rist_url
            : held->encoder_target;
        if (!held->is_bridged() && !target.empty()
            && target == ctx.lib.output_cfg.address)
        {
          ctx.ui->set_session_psk(held->psk, held->psk_aes);
        }
      }
      track_control_thread(std::thread([] { hosted_reattach(); }));
    }
  }

  // NOTE: the RIST sender is created at Start, inside run_loop() on its own
  // thread (never here / never on the UI thread). The address field only
  // updates output_cfg; it must not build or tear down the live sender.

  ctx.ui->show(argc, argv);

  // A signal must take the SAME path as the window's close button. Settings are
  // persisted after run_ui() returns, so a process killed by SIGTERM (a
  // service stop, a system shutdown, an operator's kill) used to persist
  // nothing at all — hand-typed values such as the backplane URL were lost
  // without a trace.
  std::signal(SIGTERM, request_stop);
  std::signal(SIGINT, request_stop);
  ctx.ui->start_timer(250, poll_stop_requested);

  const int result = ctx.ui->run_ui();

  // run_ui() returns with the main thread still holding the lock taken in
  // init_ui(). Release it BEFORE teardown: ctx.transporter.reset() below calls
  // rist_destroy(), which joins librist's sender thread — and an in-flight
  // stats callback (rist_stats_cb -> ui lock) would deadlock against the join
  // if we kept holding the lock. Releasing it lets that callback finish so the
  // join (and thus Exit) completes instead of freezing. Teardown code
  // re-takes the lock per-mutation (transport_log_append etc.) as needed.
  ctx.ui->unlock();

  // A ramp in flight writes the measurement (and the settings file) from its
  // own thread: joined before the save below and before the ui goes away.
  stop_upload_probe();

  // Auto-save on clean exit so the latest values persist without a click.
  save_settings_to_disk();

  // Tear down in reverse dependency order before the FLTK ui goes out of
  // scope. Each component drains its own threads / callbacks.
  stop();
  ctx.lib.preview_running = false;
  if (ctx.lib.preview_thread.joinable()) {
    ctx.lib.preview_thread.join();
  }
  if (ctx.ndi) {
    ctx.ndi->stop_preview();
    ctx.ndi.reset();
  }
  if (ctx.transporter) {
    ctx.transporter.reset();
  }
  // Tell the background hosted workers (the E3 reattach retry and the E4
  // poll) that the app is leaving, then join them: neither may call
  // transport_log()/ctx.ui once the FLTK ui is destroyed below.
  g_shutdown.store(true, std::memory_order_release);
  stop_hosted_watchdog();
  // Join any in-flight receiver-control POSTs and the upload probe before the
  // FLTK ui is destroyed so a worker cannot call transport_log()/ctx.ui after
  // teardown.
  join_control_threads();
  stop_upload_probe();
  ctx.ui = nullptr;

  return result;
}
