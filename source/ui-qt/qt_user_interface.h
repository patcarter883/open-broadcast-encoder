// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/commands.h"
#include "core/session.h"
#include "ui-qt/ui_interface.h"

class QApplication;
class QCheckBox;
class QComboBox;
class QDialog;
class QFormLayout;
class QLabel;
class QLineEdit;
class QMainWindow;
class QPlainTextEdit;
class QPushButton;
class QString;
class QStackedWidget;
class QTableWidget;
class QToolButton;
class QVBoxLayout;
class QWidget;

// The Qt front end: the ui_interface contract, in a QApplication.
class qt_user_interface final : public ui_interface
{
public:
  // `commands` is main's one table: every pane edit dispatches through it.
  explicit qt_user_interface(core::command_table* commands,
                             std::function<void()> measure_all = {});
  ~qt_user_interface() override;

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
                         FuncPtr hosted_end_session_funcptr) override;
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
  void edit_uplinks() override;
  void set_adapter_roster(const std::vector<ui_adapter>& adapters) override;
  void set_uplinks_allowed(bool allowed, std::string reason) override;
  void lock() override;
  void unlock() override;

private:
  void build_shell();
  void build_input_pane(QWidget* page);
  void build_encode_pane(QWidget* page);
  void build_destination_pane(QWidget* page);
  void apply_theme();
  void populate_panes(const core::config_patch& current);
  // The chips and read-only fields the status document decides.
  void apply_destination_state();
  void rebuild_bond_rows();
  void apply_lock_state();
  void build_session_panel(QVBoxLayout* body, QWidget* page);
  // The bridge's address, the four actions, the link fields and the token line.
  void build_bridge_panel(QVBoxLayout* body, QWidget* page);
  // The four verbs, and what the orchestrator's last word allows.
  void apply_hosted_state();
  void dispatch_hosted(core::verb id);
  void confirm_end_session();
  void apply_bridge_state();
  void dispatch_bridge(core::verb id);
  // The header's two actions, and no rule but the state document's.
  void apply_action_state(core::link_state state);
  void dispatch_action(core::verb id);
  void set_bridge_state_line(const QString& text, bool is_error);
  // One field per patch, through the table; a refusal puts the widget back.
  bool dispatch_field(const core::config_patch& patch);
  void rebuild_uplink_rows();
  void add_uplink_leg();
  void remove_uplink_leg(const std::string& name);
  void measure_uplinks();

  core::command_table* commands_ = nullptr;
  std::unique_ptr<QApplication> app_;
  std::unique_ptr<QMainWindow> window_;
  QStackedWidget* pages_ = nullptr;
  QLabel* state_chip_ = nullptr;
  QPushButton* action_start_ = nullptr;
  QPushButton* action_stop_ = nullptr;
  // The last state the document carried; a click never writes it.
  core::link_state state_ = core::link_state::idle;
  QLabel* status_message_ = nullptr;
  QLabel* tile_bandwidth_ = nullptr;
  QLabel* tile_quality_ = nullptr;
  QLabel* tile_rtt_ = nullptr;
  QLabel* tile_packets_ = nullptr;
  QLabel* tile_retransmit_ = nullptr;
  QTableWidget* peers_ = nullptr;
  QToolButton* uplinks_button_ = nullptr;
  QPlainTextEdit* transport_log_ = nullptr;
  QPlainTextEdit* encode_log_ = nullptr;
  QComboBox* input_source_ = nullptr;
  QLineEdit* input_port_ = nullptr;
  QLabel* input_status_line_ = nullptr;
  QComboBox* encode_codec_ = nullptr;
  QComboBox* encode_encoder_ = nullptr;
  QLineEdit* encode_bitrate_ = nullptr;
  QComboBox* encode_scaling_ = nullptr;
  QLineEdit* destination_address_ = nullptr;
  QLabel* destination_chip_ = nullptr;
  QLabel* rate_chip_ = nullptr;
  QLabel* psk_chip_ = nullptr;
  QLabel* session_line_ = nullptr;
  QLabel* bridge_chip_ = nullptr;
  QLineEdit* advanced_alignment_ = nullptr;
  QFormLayout* bond_form_ = nullptr;
  QWidget* bond_rows_ = nullptr;
  QLabel* bond_note_ = nullptr;
  std::vector<QLineEdit*> bond_edits_;
  QLineEdit* backplane_url_ = nullptr;
  QLineEdit* session_encoder_name_ = nullptr;
  QLabel* device_token_ = nullptr;
  QLabel* hosted_state_line_ = nullptr;
  QLabel* hosted_message_ = nullptr;
  QPushButton* hosted_signin_ = nullptr;
  QPushButton* hosted_signout_ = nullptr;
  QPushButton* hosted_allocate_ = nullptr;
  QPushButton* hosted_end_session_ = nullptr;
  QCheckBox* hosted_standby_ = nullptr;
  // Destination ▸ Bridge: one address, four actions, three link fields.
  QLineEdit* bridge_address_ = nullptr;
  QPushButton* bridge_find_ = nullptr;
  QPushButton* bridge_claim_ = nullptr;
  QPushButton* bridge_apply_ = nullptr;
  QPushButton* bridge_calibrate_ = nullptr;
  QCheckBox* bridge_encrypt_ = nullptr;
  QLineEdit* bridge_listen_ = nullptr;
  QLineEdit* bridge_forward_ = nullptr;
  QLineEdit* bridge_iface_ = nullptr;
  QLabel* bridge_state_line_ = nullptr;
  QLabel* bridge_token_ = nullptr;
  QLabel* tile_calibration_ = nullptr;
  // The modal picker, built on demand; null whenever it is closed.
  QDialog* uplinks_dialog_ = nullptr;
  QVBoxLayout* uplink_rows_ = nullptr;
  QWidget* uplink_rows_host_ = nullptr;
  QComboBox* uplink_adapter_ = nullptr;
  QLineEdit* uplink_add_weight_ = nullptr;
  QPushButton* uplink_add_button_ = nullptr;
  std::vector<ui_adapter> adapters_;
  // The status document's say over the pane; no config field holds these.
  bool destination_from_backplane_ = false;
  bool bridge_present_ = false;
  // What the bridge reports: a uid was found, a pair token is held, and busy
  // until the next report lands. The token's value never arrives here.
  std::string bridge_uid_;
  bool bridge_known_ = false;
  bool bridge_token_set_ = false;
  bool bridge_calibrate_enabled_ = false;
  bool bridge_busy_ = false;
  bool calibration_before_session_ = true;
  std::string session_id_;
  std::string session_state_;
  std::string psk_state_;
  std::string encoder_name_;
  // The configuration the widgets show; a patch compares against it.
  core::config_patch model_;
  // Set while the widgets are written from the model, so no edit is inferred.
  bool loading_ = false;
  bool session_idle_ = true;
  bool chip_failed_ = false;
  std::string rate_owner_;
  // The token's presence, never its value: set_hosted_token drops the string.
  bool hosted_token_set_ = false;
  bool hosted_held_ = false;
  bool hosted_busy_ = false;
  std::function<void()> measure_all_;
};
