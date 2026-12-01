// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <algorithm>
#include <cstddef>
#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <FL/Fl.H>
#include <FL/Fl_Flex.H>
#include <FL/Fl_Output.H>
#include <FL/Fl_Text_Buffer.H>
#include <FL/Fl_Text_Display.H>
#include <stdint.h>

#include "lib/lib.h"
#include "ui/ui_interface.h"
// The End Session action's rules -- the enable predicate, the two-click arm and
// the stop-then-deallocate order -- live in a header with no FLTK in it so they
// are pinned by tests; this class is their only caller in the UI.
#include "ui/end_session_flow.h"
// The widget tree comes from the design file: ui.fld is turned into
// ui_widgets.{h,cpp} by fluid at build time, and declares every panel, row,
// label, output and button as a public member of `ui_widgets`, plus the static
// Fl_Menu_Item arrays and the menu pointers. This header adds the behaviour.
//
// Editing the layout means editing ui.fld in fluid -- ui_widgets.h and
// ui_widgets.cpp are regenerated on every build and are not in version control.
#include "ui/ui_widgets.h"

// user_interface is the generated widget tree plus everything the design file
// cannot express: the callbacks, the thread-safe setters, the log buffers and
// the model pointers. The generated constructor runs first (base class), so by
// the time this class's constructor body runs every widget already exists.
class user_interface
    : public ui_interface
    , public ui_widgets
{
public:
  user_interface(std::function<void()> measure_all = {});
  ~user_interface() override;
  void post(std::function<void()> task) override;
  void start_timer(int ms, std::function<void()> tick) override;
  void show(int argc, char** argv) override;
  void layout() override;
  void init_ui_callbacks(input_config* input_c,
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
                         FuncPtr refresh_capture_funcptr) override;
  void apply_settings(const input_config& input_c,
                      const encode_config& encode_c,
                      const output_config& output_c,
                      const std::string& encoder_name,
                      const bridge_control_config& bridge_c,
                      const hosted_config& hosted_c) override;
  void set_config(const core::config_patch& current) override;
  void set_encode_state(const std::string& text, bool is_failed) override;
  void set_input_status(const std::string& text) override;
  void set_bridge_discovered(const std::string& uid,
                             const std::string& address,
                             const std::string& text,
                             bool is_error) override;
  void set_bridge_token(const std::string& token) override;
  void set_bridge_message(const std::string& text, bool is_error) override;
  void set_bridge_calibration(const std::string& text, bool is_error) override;
  void set_bridge_calibrate_enabled(bool on) override;
  void set_upload_calibration(const std::string& text, bool is_error) override;
  void set_upload_calibrate_enabled(bool on) override;
  void refresh_uplinks_label() override;
  void set_hosted_state(const std::string& text, bool is_error) override;
  void set_hosted_token(const std::string& token) override;
  void set_hosted_session_held(bool held) override;
  void set_stream_stopped() override;
  void set_capture_sources(
      const std::vector<std::pair<std::string, std::string>>& sources,
      const std::string& message,
      bool is_error) override;
  void set_encoder_target(const std::string& url) override;
  void set_session_psk(const std::string& psk, int psk_aes) override;
  void set_link_peers(const std::vector<std::string>& rows) override;
  void set_status(const core::status_snapshot& status) override;
  void set_wan_telemetry(int quality, int rtt_ms) override;
  void set_hosted_ids(long device_id, long bridge_id) override;
  void transport_log_append(const std::string& msg) const override;
  void encode_log_append(const std::string& msg) const override;
  void init_ui() override;
  int run_ui() override;
  void request_close() override;
  void add_ndi_choices(const std::vector<std::string>& choice_names) override;
  void clear_ndi_choices() override;
  void set_ndi_available(bool available) override;
  void choose_capture_input(input_config* input_config) override;
  void refresh_capture(FuncPtr refresh_capture_funcptr) override;
  // Stable storage backing the capture picker's labels and the addresses held
  // in each item's user_data, so both outlive the Fl_Choice's items.
  std::vector<std::string> capture_label_storage;
  std::vector<std::string> capture_address_storage;
  void edit_uplinks() override;
  void set_adapter_roster(const std::vector<ui_adapter>& adapters) override;
  void set_uplinks_allowed(bool allowed, std::string reason) override;
  bool uplinks_allowed_ = true;
  void lock() override;
  void unlock() override;

private:
  // A posted task: owned until its callback runs or teardown frees it.
  struct posted_task
  {
    user_interface* ui;
    std::function<void()> fn;
  };
  mutable std::mutex post_mutex;
  std::vector<posted_task*> posted_tasks;
  static void run_posted(void* data);
  // Frees `task` if it is still queued; false means something already ran it.
  bool take_posted(posted_task* task);
  std::function<void()> timer_tick;
  double timer_seconds = 0.0;
  static void run_timer(void* data);
  Fl_Text_Buffer transport_log_buffer;
  Fl_Text_Buffer encode_log_buffer;
  // Lines logged before init_ui_callbacks binds the buffers are held here and
  // replayed on flush: FLTK's insert() reads the display's buffer, which is
  // null until then.
  static constexpr std::size_t kMaxPendingLogLines = 200;
  mutable std::mutex log_mutex;
  mutable bool logs_ready = false;
  mutable std::vector<std::string> pending_transport_log;
  mutable std::vector<std::string> pending_encode_log;
  void append_log(Fl_Text_Display* display,
                  std::vector<std::string>& pending,
                  const std::string& msg) const;
  void flush_pending_logs();
  // The per-peer leg rows (4c): created once, hidden until the sender reports
  // legs. Never resized from the stats thread, so no widget is allocated there.
  std::vector<Fl_Output*> link_peer_rows;
  std::size_t link_peer_rows_shown = 0;
  void init_link_peer_rows();
  // Owns the storage backing the user_data pointers attached to NDI
  // Fl_Choice items so they remain valid for the lifetime of the choice.
  std::vector<std::string> ndi_choice_storage;
  // Whether the startup probe found the NDI runtime. A missing runtime must not
  // cost a monitor thread or a device refresh that can only fail.
  bool ndi_enabled = false;
  // The input model Start refuses to run when it names NDI and the runtime is
  // missing; apply_settings restores that model before the operator sees it.
  input_config* input_cfg_ptr = nullptr;
  void choose_ndi_input(input_config* input_config);
  void choose_input_protocol(input_config* input_config,
                             FuncPtr refresh_ndi_funcptr,
                             FuncPtr refresh_capture_funcptr);
  void input_listen_port_cb(input_config* input_config);
  void input_rist_address_cb(output_config* output_config,
                             FuncPtr input_rist_address_funcptr);
  void select_codec(encode_config* encode_config);
  void select_encoder(encode_config* encode_config);
  void select_bitrate_source(encode_config* encode_config,
                             FuncPtr scaling_source_changed_funcptr);
  void encode_bitrate_cb(encode_config* encode_config);
  void mpegts_alignment_cb(encode_config* encode_config);
  // Instance identity
  void encoder_name_cb(std::string* encoder_name);
  // Bridge (LAN) control callbacks
  void bridge_address_cb(bridge_control_config* bridge_config);
  void wan_encryption_cb(bridge_control_config* bridge_config);
  void bridge_listen_cb(bridge_control_config* bridge_config);
  void bridge_miface_cb(bridge_control_config* bridge_config);
  void bridge_forward_cb(bridge_control_config* bridge_config);
  void bridge_interface_cb(bridge_control_config* bridge_config);
  void bridge_find(FuncPtr find_funcptr);
  void bridge_claim(FuncPtr claim_funcptr);
  void bridge_apply(FuncPtr apply_funcptr);
  void bridge_calibrate(FuncPtr calibrate_funcptr);
  // The upload probe lives in main.cpp for the same reason: it drives the RIST
  // sender and runs for seconds at a time.
  void calibrate_upload(FuncPtr calibrate_funcptr);
  // The model the bridge widgets edit. Held as a pointer (set once in
  // init_ui_callbacks) so the thread-safe setters can update the model as well
  // as the widgets -- a worker thread must never write the config directly.
  bridge_control_config* bridge_config_ptr = nullptr;
  // Hosted control-plane callbacks
  void hosted_url_cb(hosted_config* hosted_config);
  void hosted_allocate(FuncPtr allocate_funcptr);
  void hosted_sign_in(FuncPtr signin_funcptr);
  void hosted_sign_out(FuncPtr signout_funcptr);
  // The two-step End Session: the first click arms it (label changes, a 5 s
  // timer reverts), the second inside that window runs the action. The work
  // itself is in main.cpp, off the UI thread, like every other hosted action:
  // it stops and joins the encode, cancels the probe, then deallocates.
  void hosted_end_session(FuncPtr end_session_funcptr);
  static void end_session_timeout_cb(void* data);
  // End Session is actionable whenever a session is held. A live feed is not a
  // reason to grey it out: the action stops the stream itself. Called from the
  // setters and from start()/stop(), all under the FLTK lock.
  void refresh_end_session();
  // The arm/confirm state behind the two clicks above.
  end_session_flow::confirm end_session_confirm;
  bool hosted_session_held = false;
  // The model the hosted widgets edit; set once in init_ui_callbacks, so the
  // thread-safe setters update the model as well as the widgets.
  hosted_config* hosted_config_ptr = nullptr;
  // The model behind the RIST output address, held for the same reason: an
  // allocation can move the encoder's target, and that write must not happen on
  // a worker thread.
  output_config* output_config_ptr = nullptr;
  // The Measure all press in the picker: main runs the per-leg probe.
  std::function<void()> measure_all_uplinks_;
  void start(FuncPtr start_funcptr);
  void stop(FuncPtr stop_funcptr);
  void save_settings(FuncPtr save_settings_funcptr);
  void refresh_ndi_devices(FuncPtr refresh_ndi_funcptr);
  void btn_preview_input_cb(FuncPtr preview_src_funcptr);
};
