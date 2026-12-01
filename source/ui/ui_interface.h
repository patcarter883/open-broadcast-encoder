// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "core/session.h"
#include "core/status.h"
#include "lib/lib.h"

// ui_widgets.h (generated) owns this alias; the contract must not include it.
using FuncPtr = void (*)();

// One interface a pane may add a leg over, as plain data: no net:: type here.
struct ui_adapter
{
  std::string name;
  std::string ipv4;
};

// Everything main.cpp drives the UI through: the contract a front end
// implements. Every method is safe to call from any thread; the implementation
// marshals to its UI thread.
class ui_interface
{
public:
  virtual ~ui_interface() = default;
  // Runs `task` on the UI thread: the model may only be written there.
  virtual void post(std::function<void()> task) = 0;
  // Repeats `tick` every `ms` milliseconds on the UI thread.
  virtual void start_timer(int ms, std::function<void()> tick) = 0;
  // Shows the window and then walks the flex tree once, so the layout the
  // design file describes is what is actually on screen.
  virtual void show(int argc, char** argv) = 0;
  virtual void layout() = 0;
  virtual void init_ui_callbacks(input_config* input_c,
                                 encode_config* encode_c,
                                 output_config* output_c,
                                 std::string* encoder_name,
                                 bridge_control_config* bridge_c,
                                 hosted_config* hosted_c,
                                 FuncPtr start_funcptr,
                                 FuncPtr stop_funcptr,
                                 FuncPtr ndi_refresh_funcptr,
                                 FuncPtr input_rist_address_funcptr,
                                 FuncPtr preview_src_funcptr,
                                 FuncPtr scaling_source_changed_funcptr,
                                 FuncPtr save_settings_funcptr,
                                 FuncPtr bridge_find_funcptr,
                                 FuncPtr bridge_claim_funcptr,
                                 FuncPtr bridge_apply_funcptr,
                                 FuncPtr bridge_calibrate_funcptr,
                                 FuncPtr calibrate_upload_funcptr,
                                 FuncPtr hosted_allocate_funcptr,
                                 FuncPtr hosted_signin_funcptr,
                                 FuncPtr hosted_signout_funcptr,
                                 FuncPtr hosted_end_session_funcptr,
                                 FuncPtr refresh_capture_funcptr) = 0;
  // Push persisted configs into the widgets after settings::load(). Call once,
  // on the main thread, after init_ui_callbacks() and before show().
  virtual void apply_settings(const input_config& input_c,
                              const encode_config& encode_c,
                              const output_config& output_c,
                              const std::string& encoder_name,
                              const bridge_control_config& bridge_c,
                              const hosted_config& hosted_c) = 0;
  // Every field set is the current configuration; a patch carries only what
  // changed. Populates the widgets without dispatching anything back.
  virtual void set_config(const core::config_patch& current) = 0;
  // Show the encode lifecycle state. Safe to call from a non-UI thread: takes
  // the FLTK lock for the widget write and, when is_failed, presents the
  // buttons as stopped (Start available, Stop inactive) because the send loop
  // has already ended.
  virtual void set_encode_state(const std::string& text, bool is_failed) = 0;
  // The input reader's state (listening / connected / frames). Separate from
  // the encode lifecycle: "Streaming" with no input attached is not streaming.
  virtual void set_input_status(const std::string& text) = 0;
  // Bridge state. Safe to call from a background thread: takes the FLTK lock.
  // set_bridge_discovered updates the model AND the widgets, so a worker never
  // touches the config directly. set_bridge_token never displays the token --
  // the pane only ever says whether one is held.
  virtual void set_bridge_discovered(const std::string& uid,
                                     const std::string& address,
                                     const std::string& text,
                                     bool is_error) = 0;
  virtual void set_bridge_token(const std::string& token) = 0;
  virtual void set_bridge_message(const std::string& text, bool is_error) = 0;
  // The calibration report, and the DT-28 enable rule. Both take the FLTK lock.
  virtual void set_bridge_calibration(const std::string& text,
                                      bool is_error) = 0;
  virtual void set_bridge_calibrate_enabled(bool on) = 0;
  // The measured uplink, read-only: the figure and when it was taken. Takes the
  // FLTK lock, so a probe worker can report its result directly.
  virtual void set_upload_calibration(const std::string& text,
                                      bool is_error) = 0;
  // The probe writes test traffic to the destination, so it is unavailable
  // while a stream is up -- the same rule the bridge's calibrate follows.
  virtual void set_upload_calibrate_enabled(bool on) = 0;
  // "Uplinks" or "Uplinks (2)": the pane's one indication that a bond is
  // configured, without opening the picker.
  virtual void refresh_uplinks_label() = 0;
  // Hosted sign-in state. Same rules: takes the FLTK lock, so it is safe from a
  // background thread, and the token is never rendered -- only set/not-set.
  virtual void set_hosted_state(const std::string& text, bool is_error) = 0;
  virtual void set_hosted_token(const std::string& token) = 0;
  // Whether a hosted session is held on disk, which is what makes End Session
  // actionable. The button is alive whenever this is true, streaming or not:
  // End Session stops the stream itself. Safe from any thread (FLTK lock).
  virtual void set_hosted_session_held(bool held) = 0;
  // The stream went down without Stop being pressed -- End Session stops it as
  // part of closing the session. Presents the pair as stopped and re-evaluates
  // End Session. Safe from any thread (FLTK lock).
  virtual void set_stream_stopped() = 0;
  // The LAN cameras found by the capture browse (MC4). Runs on the same kind of
  // tracked background thread as the bridge actions, so it takes the FLTK lock
  // and repopulates the picker from a worker without touching the config.
  // `sources` is (label, address) pairs -- the operator selects by NAME, the
  // address is what the reader binds toward. `message` reports the browse
  // outcome (found N, or an error).
  virtual void set_capture_sources(
      const std::vector<std::pair<std::string, std::string>>& sources,
      const std::string& message,
      bool is_error) = 0;
  // Where the encoder should SEND, decided by an allocation (DT-20.1): the
  // bridge's listen URL when the portal routed through one, else the node's
  // rist_url. Takes the FLTK lock and updates the model and the widget
  // together, like the bridge setters -- a worker must never write the config
  // directly.
  virtual void set_encoder_target(const std::string& url) = 0;
  // The session's RIST PSK for the DIRECT leg, handed over with the target it
  // belongs to. A dedicated field on the model (H2: secrets never enter URLs),
  // registered with the secrets registry so no log line can carry it. An empty
  // psk clears the key, which is what a bridged session and a manual address
  // both need. Takes the FLTK lock; safe from a worker thread.
  virtual void set_session_psk(const std::string& psk, int psk_aes) = 0;
  // One line per bonded RIST peer (4c), already formatted, in peer-id order.
  // Rows are created once in the constructor and shown/hidden here, so the RIST
  // stats thread never allocates widgets; the panel grows to the number of legs
  // and shrinks back. Called under ui.lock() from the stats callback.
  virtual void set_link_peers(const std::vector<std::string>& rows) = 0;
  // The session's whole status document; called under the caller's lock.
  virtual void set_status(const core::status_snapshot& status) = 0;
  virtual void set_wan_telemetry(int quality, int rtt_ms) = 0;
  // The ids the token was minted against, and the backplane's row for the
  // bridge this encoder is driving. Written together because they are learned
  // at different times and a partial update would zero the other.
  virtual void set_hosted_ids(long device_id, long bridge_id) = 0;
  virtual void transport_log_append(const std::string& msg) const = 0;
  virtual void encode_log_append(const std::string& msg) const = 0;
  virtual void init_ui() = 0;
  virtual int run_ui() = 0;
  // Close the main window, so Fl::run() returns by the same path the window's
  // own close button takes. Signal-driven shutdown calls this so the settings
  // save still runs instead of the process dying with the values in memory.
  virtual void request_close() = 0;
  virtual void add_ndi_choices(
      const std::vector<std::string>& choice_names) = 0;
  virtual void clear_ndi_choices() = 0;
  // Apply the startup runtime probe to the NDI options group: with no NDI
  // runtime on this machine the picker and its refresh button are inactive and
  // the group's status line says where the runtime comes from; with the runtime
  // present both stay usable and the line is empty. Safe from any thread (FLTK
  // lock); called once before show().
  virtual void set_ndi_available(bool available) = 0;
  // Capture (MC4) picker callbacks, mirroring the NDI picker. The chooser
  // writes the selected camera's ADDRESS to the model's capture_address (on the
  // FLTK thread, from the menu item's user_data); the browse worker goes
  // through set_capture_sources instead.
  virtual void choose_capture_input(input_config* input_config) = 0;
  virtual void refresh_capture(FuncPtr refresh_capture_funcptr) = 0;
  // The uplink picker (bonding). Lists this host's usable adapters, appends the
  // chosen one to output_config::uplinks, and removes the selected entry. The
  // model is written in place on the UI thread, so Save Settings persists it.
  virtual void edit_uplinks() = 0;
  // The adapters a leg could be added over, pushed whenever the set changes.
  virtual void set_adapter_roster(const std::vector<ui_adapter>& adapters) = 0;
  // A bridged session sends one link, so the picker states why it is closed.
  virtual void set_uplinks_allowed(bool allowed, std::string reason) = 0;
  virtual void lock() = 0;
  virtual void unlock() = 0;
};
