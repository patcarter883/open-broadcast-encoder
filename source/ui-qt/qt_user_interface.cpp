// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <QAbstractItemView>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFile>
#include <QFontMetrics>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMessageBox>
#include <QMetaObject>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QTabBar>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextCursor>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>
#include <utility>

#include "ui-qt/qt_user_interface.h"

#include "core/config_patch_json.h"

namespace
{
// A caption over a figure: the dashboard's unit of information.
QLabel* add_tile(QHBoxLayout* row, const char* caption)
{
  auto* tile = new QWidget;
  tile->setObjectName(QStringLiteral("tile"));
  auto* column = new QVBoxLayout(tile);
  column->setContentsMargins(14, 9, 14, 9);
  column->setSpacing(2);
  auto* label = new QLabel(QString::fromUtf8(caption), tile);
  label->setObjectName(QStringLiteral("tileCaption"));
  auto* value = new QLabel(QStringLiteral("-"), tile);
  value->setObjectName(QStringLiteral("tileValue"));
  column->addWidget(label);
  column->addWidget(value);
  row->addWidget(tile, 1);
  return value;
}

QToolButton* add_rail_button(QVBoxLayout* rail,
                             const char* glyph,
                             const char* name)
{
  auto* button = new QToolButton;
  button->setObjectName(QStringLiteral("railButton"));
  button->setText(QString::fromUtf8(glyph));
  button->setToolTip(QString::fromUtf8(name));
  button->setCheckable(true);
  button->setFixedSize(38, 38);
  rail->addWidget(button, 0, Qt::AlignHCenter);
  return button;
}

QPlainTextEdit* add_log(QHBoxLayout* row,
                        const char* caption,
                        const char* object_name)
{
  auto* pane = new QWidget;
  auto* column = new QVBoxLayout(pane);
  column->setContentsMargins(0, 0, 0, 0);
  column->setSpacing(4);
  auto* label = new QLabel(QString::fromUtf8(caption), pane);
  label->setObjectName(QStringLiteral("logCaption"));
  auto* edit = new QPlainTextEdit(pane);
  edit->setObjectName(QString::fromUtf8(object_name));
  edit->setPlaceholderText(QStringLiteral("No messages yet."));
  edit->setReadOnly(true);
  edit->setLineWrapMode(QPlainTextEdit::WidgetWidth);
  edit->setMaximumBlockCount(5000);
  column->addWidget(label);
  column->addWidget(edit);
  row->addWidget(pane, 1);
  return edit;
}

// A combo whose items carry an enum value as their data: -1 means absent.
void select_combo_data(QComboBox* combo, int value)
{
  const int index = combo->findData(value);
  if (index >= 0) {
    combo->setCurrentIndex(index);
  }
}

// The writers run on arbitrary threads, so the pane is only written by the
// loop.
void append_line(QPlainTextEdit* pane, const std::string& msg)
{
  if (pane == nullptr) {
    return;
  }
  const QString text = QString::fromStdString(msg);
  QMetaObject::invokeMethod(
      pane,
      [pane, text]
      {
        QTextCursor cursor = pane->textCursor();
        cursor.movePosition(QTextCursor::End);
        pane->setTextCursor(cursor);
        pane->insertPlainText(text.endsWith('\n') ? text : text + u'\n');
        pane->ensureCursorVisible();
      },
      Qt::QueuedConnection);
}
}  // namespace

qt_user_interface::qt_user_interface(core::command_table* commands,
                                     std::function<void()> measure_all)
    : commands_(commands)
    , measure_all_(std::move(measure_all))
{
}

qt_user_interface::~qt_user_interface() = default;

void qt_user_interface::init_ui()
{
  // QApplication takes argv by reference and may rewrite it, so it is a
  // fixture.
  static int argc = 1;
  static char name[] = "open-broadcast-encoder";
  static char* argv[] = {name, nullptr};
  app_ = std::make_unique<QApplication>(argc, argv);
  build_shell();
  apply_theme();
}

void qt_user_interface::build_shell()
{
  window_ = std::make_unique<QMainWindow>();
  window_->setWindowTitle(QStringLiteral("open-broadcast-encoder"));
  window_->resize(1180, 760);

  auto* central = new QWidget(window_.get());
  auto* root = new QHBoxLayout(central);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);

  auto* rail = new QWidget(central);
  rail->setObjectName(QStringLiteral("rail"));
  rail->setFixedWidth(58);
  auto* rail_column = new QVBoxLayout(rail);
  rail_column->setContentsMargins(0, 12, 0, 12);
  rail_column->setSpacing(5);

  auto* mark = new QLabel(QStringLiteral("ob"), rail);
  mark->setObjectName(QStringLiteral("mark"));
  mark->setAlignment(Qt::AlignCenter);
  mark->setFixedSize(30, 30);
  rail_column->addWidget(mark, 0, Qt::AlignHCenter);
  rail_column->addSpacing(6);

  struct RailArea
  {
    const char* glyph;
    const char* name;
  };
  const RailArea areas[] = {
      {"⌁", "Input"},
      {"▤", "Encode"},
      {"⇥", "Destination"},
      {"⇄", "LAN bridge"},
      {"☁", "Hosted session"},
  };
  auto* area_group = new QButtonGroup(rail);
  area_group->setExclusive(true);
  int checked = 0;
  for (const RailArea& area : areas) {
    QToolButton* button = add_rail_button(rail_column, area.glyph, area.name);
    area_group->addButton(button);
    button->setChecked(checked == 0);
    ++checked;
  }

  auto* separator = new QWidget(rail);
  separator->setObjectName(QStringLiteral("railSep"));
  separator->setFixedSize(22, 1);
  rail_column->addWidget(separator, 0, Qt::AlignHCenter);

  uplinks_button_ = add_rail_button(rail_column, "◱", "Uplinks");
  uplinks_button_->setCheckable(false);
  QObject::connect(uplinks_button_,
                   &QToolButton::clicked,
                   window_.get(),
                   [this] { edit_uplinks(); });

  rail_column->addStretch(1);

  QToolButton* settings = add_rail_button(rail_column, "⚙", "Settings file");
  settings->setCheckable(false);
  QToolButton* exit = add_rail_button(rail_column, "⏻", "Exit");
  exit->setCheckable(false);
  QObject::connect(
      exit, &QToolButton::clicked, window_.get(), [this] { request_close(); });

  auto* content = new QWidget(central);
  content->setObjectName(QStringLiteral("content"));
  auto* body = new QVBoxLayout(content);
  body->setContentsMargins(16, 12, 16, 12);
  body->setSpacing(12);

  auto* header = new QHBoxLayout();
  header->setSpacing(10);
  auto* title = new QLabel(QStringLiteral("Stream health"), content);
  title->setObjectName(QStringLiteral("title"));
  auto* subtitle =
      new QLabel(QStringLiteral("open-broadcast-encoder"), content);
  subtitle->setObjectName(QStringLiteral("subtitle"));
  state_chip_ = new QLabel(QStringLiteral("Idle"), content);
  state_chip_->setObjectName(QStringLiteral("stateChip"));
  action_start_ = new QPushButton(QStringLiteral("Start"), content);
  action_start_->setObjectName(QStringLiteral("actionStart"));
  action_start_->setProperty("action", QStringLiteral("primary"));
  action_start_->setCursor(Qt::PointingHandCursor);
  action_stop_ = new QPushButton(QStringLiteral("Stop"), content);
  action_stop_->setObjectName(QStringLiteral("actionStop"));
  action_stop_->setProperty("action", QStringLiteral("stop"));
  action_stop_->setCursor(Qt::PointingHandCursor);
  QObject::connect(action_start_,
                   &QPushButton::clicked,
                   window_.get(),
                   [this] { dispatch_action(core::verb::start); });
  QObject::connect(action_stop_,
                   &QPushButton::clicked,
                   window_.get(),
                   [this] { dispatch_action(core::verb::stop); });
  header->addWidget(title);
  header->addWidget(subtitle);
  header->addStretch(1);
  header->addWidget(action_start_);
  header->addWidget(action_stop_);
  header->addWidget(state_chip_);
  apply_action_state(state_);
  body->addLayout(header);

  auto* tabs = new QTabBar(content);
  tabs->setObjectName(QStringLiteral("tabRow"));
  tabs->setDrawBase(false);
  tabs->setExpanding(false);
  for (const char* name : {"Status", "Input", "Encode", "Destination"}) {
    tabs->addTab(QString::fromUtf8(name));
  }
  body->addWidget(tabs);

  pages_ = new QStackedWidget(content);
  pages_->setObjectName(QStringLiteral("pages"));
  body->addWidget(pages_, 1);
  QObject::connect(
      tabs, &QTabBar::currentChanged, pages_, &QStackedWidget::setCurrentIndex);

  auto* status_page = new QWidget(pages_);
  auto* status_body = new QVBoxLayout(status_page);
  status_body->setContentsMargins(0, 0, 0, 0);
  status_body->setSpacing(12);
  pages_->addWidget(status_page);

  auto* tiles = new QWidget(status_page);
  tiles->setObjectName(QStringLiteral("tiles"));
  auto* tile_row = new QHBoxLayout(tiles);
  tile_row->setContentsMargins(0, 0, 0, 0);
  tile_row->setSpacing(10);
  tile_bandwidth_ = add_tile(tile_row, "Sending");
  tile_quality_ = add_tile(tile_row, "Link quality");
  tile_rtt_ = add_tile(tile_row, "RTT");
  tile_packets_ = add_tile(tile_row, "Packets");
  tile_retransmit_ = add_tile(tile_row, "Retransmit");
  tile_calibration_ = add_tile(tile_row, "Bridge calibration");
  tile_calibration_->setObjectName(QStringLiteral("tileCalibration"));
  tile_calibration_->setText(QStringLiteral("no calibration"));
  status_body->addWidget(tiles);

  peers_ = new QTableWidget(0, 1, status_page);
  set_link_peers({});
  peers_->setObjectName(QStringLiteral("peers"));
  peers_->horizontalHeader()->setVisible(false);
  peers_->verticalHeader()->setVisible(false);
  peers_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  peers_->setSelectionMode(QAbstractItemView::NoSelection);
  peers_->setFocusPolicy(Qt::NoFocus);
  peers_->setShowGrid(false);
  // One column: stretch, so the empty-state hint is never elided.
  peers_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
  status_body->addWidget(peers_, 1);

  auto* log_strip = new QWidget(status_page);
  log_strip->setObjectName(QStringLiteral("logStrip"));
  log_strip->setMinimumHeight(150);
  auto* log_row = new QHBoxLayout(log_strip);
  log_row->setContentsMargins(0, 0, 0, 0);
  log_row->setSpacing(10);
  transport_log_ = add_log(log_row, "Transport", "transportLog");
  encode_log_ = add_log(log_row, "Encode", "encodeLog");
  status_body->addWidget(log_strip, 2);

  auto* input_page = new QWidget(pages_);
  build_input_pane(input_page);
  pages_->addWidget(input_page);

  auto* encode_page = new QWidget(pages_);
  build_encode_pane(encode_page);
  pages_->addWidget(encode_page);

  auto* destination_page = new QWidget(pages_);
  build_destination_pane(destination_page);
  pages_->addWidget(destination_page);

  root->addWidget(rail);
  root->addWidget(content, 1);
  window_->setCentralWidget(central);

  status_message_ = new QLabel(QStringLiteral("Ready"), window_.get());
  status_message_->setObjectName(QStringLiteral("statusMessage"));
  window_->statusBar()->addWidget(status_message_);
}

void qt_user_interface::apply_theme()
{
  QFile theme(QStringLiteral(":/theme.qss"));
  if (theme.open(QIODevice::ReadOnly | QIODevice::Text)) {
    window_->setStyleSheet(QString::fromUtf8(theme.readAll()));
  }
}

void qt_user_interface::post(std::function<void()> task)
{
  if (window_ == nullptr) {
    return;
  }
  QMetaObject::invokeMethod(
      window_.get(),
      [task = std::move(task)] { task(); },
      Qt::QueuedConnection);
}

void qt_user_interface::start_timer(int ms, std::function<void()> tick)
{
  // The timer has to be born on the UI thread, and post() is the only door to
  // it.
  post(
      [this, ms, tick = std::move(tick)]
      {
        auto* timer = new QTimer(window_.get());
        timer->setTimerType(Qt::CoarseTimer);
        QObject::connect(
            timer, &QTimer::timeout, window_.get(), [tick] { tick(); });
        timer->start(ms);
      });
}

void qt_user_interface::show(int, char**)
{
  if (window_ != nullptr) {
    window_->show();
  }
}

void qt_user_interface::layout() {}

void qt_user_interface::init_ui_callbacks(input_config*,
                                          encode_config*,
                                          output_config*,
                                          std::string*,
                                          bridge_control_config*,
                                          hosted_config*,
                                          FuncPtr,
                                          FuncPtr,
                                          FuncPtr,
                                          FuncPtr,
                                          FuncPtr,
                                          FuncPtr,
                                          FuncPtr,
                                          FuncPtr,
                                          FuncPtr,
                                          FuncPtr,
                                          FuncPtr,
                                          FuncPtr,
                                          FuncPtr,
                                          FuncPtr,
                                          FuncPtr,
                                          FuncPtr)
{
}

void qt_user_interface::apply_settings(const input_config&,
                                       const encode_config&,
                                       const output_config&,
                                       const std::string&,
                                       const bridge_control_config&,
                                       const hosted_config&)
{
}

void qt_user_interface::build_input_pane(QWidget* page)
{
  auto* form = new QFormLayout(page);
  form->setContentsMargins(0, 0, 0, 0);
  form->setSpacing(10);

  input_source_ = new QComboBox(page);
  input_source_->setObjectName(QStringLiteral("inputSource"));
  struct named_source
  {
    const char* label;
    input_mode mode;
  };
  const named_source sources[] = {
      {"Test Source", input_mode::testsrc},
      {"MPEG-TS", input_mode::mpegts},
      {"SDP-RTP", input_mode::sdp},
      {"NDI", input_mode::ndi},
      {"OBS Raw", input_mode::raw_local},
  };
  for (const named_source& source : sources) {
    input_source_->addItem(QString::fromUtf8(source.label),
                           static_cast<int>(source.mode));
  }
  form->addRow(QStringLiteral("Source"), input_source_);

  input_port_ = new QLineEdit(page);
  input_port_->setObjectName(QStringLiteral("inputPort"));
  form->addRow(QStringLiteral("Listen port"), input_port_);

  auto* preview = new QPushButton(QStringLiteral("Preview Input"), page);
  preview->setObjectName(QStringLiteral("previewInput"));
  form->addRow(QString(), preview);

  input_status_line_ = new QLabel(QStringLiteral("not started"), page);
  input_status_line_->setObjectName(QStringLiteral("inputStatusLine"));
  form->addRow(QStringLiteral("Input"), input_status_line_);

  QObject::connect(input_source_,
                   &QComboBox::currentIndexChanged,
                   page,
                   [this]
                   {
                     if (loading_ || input_source_->currentIndex() < 0) {
                       return;
                     }
                     const auto mode = static_cast<input_mode>(
                         input_source_->currentData().toInt());
                     if (model_.selected_input_mode.has_value()
                         && *model_.selected_input_mode == mode)
                     {
                       return;
                     }
                     core::config_patch patch;
                     patch.selected_input_mode = mode;
                     dispatch_field(patch);
                   });

  QObject::connect(
      input_port_,
      &QLineEdit::editingFinished,
      page,
      [this]
      {
        if (loading_) {
          return;
        }
        const std::string text = input_port_->text().trimmed().toStdString();
        if (model_.listen_port.has_value() && *model_.listen_port == text) {
          return;
        }
        core::config_patch patch;
        patch.listen_port = text;
        dispatch_field(patch);
      });

  QObject::connect(preview,
                   &QPushButton::clicked,
                   page,
                   [this]
                   {
                     if (commands_ != nullptr) {
                       static_cast<void>(commands_->dispatch(
                           {core::verb::preview_start, {}}));
                     }
                   });

  apply_lock_state();
}

void qt_user_interface::build_encode_pane(QWidget* page)
{
  auto* form = new QFormLayout(page);
  form->setContentsMargins(0, 0, 0, 0);
  form->setSpacing(10);

  encode_codec_ = new QComboBox(page);
  encode_codec_->setObjectName(QStringLiteral("encodeCodec"));
  encode_codec_->addItem(QStringLiteral("H264"), static_cast<int>(codec::h264));
  encode_codec_->addItem(QStringLiteral("H265"), static_cast<int>(codec::h265));
  encode_codec_->addItem(QStringLiteral("AV1"), static_cast<int>(codec::av1));
  form->addRow(QStringLiteral("Send as"), encode_codec_);

  encode_encoder_ = new QComboBox(page);
  encode_encoder_->setObjectName(QStringLiteral("encodeEncoder"));
  encode_encoder_->addItem(QStringLiteral("AMD"),
                           static_cast<int>(encoder::amd));
  encode_encoder_->addItem(QStringLiteral("NVENC"),
                           static_cast<int>(encoder::nvenc));
  encode_encoder_->addItem(QStringLiteral("QSV"),
                           static_cast<int>(encoder::qsv));
  encode_encoder_->addItem(QStringLiteral("Software"),
                           static_cast<int>(encoder::software));
  form->addRow(QStringLiteral("Encoder"), encode_encoder_);

  encode_bitrate_ = new QLineEdit(page);
  encode_bitrate_->setObjectName(QStringLiteral("encodeBitrate"));
  form->addRow(QStringLiteral("Bitrate (kbit/s)"), encode_bitrate_);

  encode_scaling_ = new QComboBox(page);
  encode_scaling_->setObjectName(QStringLiteral("encodeScaling"));
  encode_scaling_->addItem(QStringLiteral("Local"),
                           static_cast<int>(bitrate_source::local));
  encode_scaling_->addItem(QStringLiteral("Remote OOB"),
                           static_cast<int>(bitrate_source::remote_oob));
  form->addRow(QStringLiteral("Scaling source"), encode_scaling_);

  QObject::connect(encode_codec_,
                   &QComboBox::currentIndexChanged,
                   page,
                   [this]
                   {
                     if (loading_) {
                       return;
                     }
                     const auto value = static_cast<codec>(
                         encode_codec_->currentData().toInt());
                     if (model_.selected_codec.has_value()
                         && *model_.selected_codec == value) {
                       return;
                     }
                     core::config_patch patch;
                     patch.selected_codec = value;
                     dispatch_field(patch);
                   });

  QObject::connect(encode_encoder_,
                   &QComboBox::currentIndexChanged,
                   page,
                   [this]
                   {
                     if (loading_) {
                       return;
                     }
                     const auto value = static_cast<encoder>(
                         encode_encoder_->currentData().toInt());
                     if (model_.selected_encoder.has_value()
                         && *model_.selected_encoder == value) {
                       return;
                     }
                     core::config_patch patch;
                     patch.selected_encoder = value;
                     dispatch_field(patch);
                   });

  QObject::connect(encode_bitrate_,
                   &QLineEdit::editingFinished,
                   page,
                   [this]
                   {
                     if (loading_) {
                       return;
                     }
                     bool ok = false;
                     const int kbps =
                         encode_bitrate_->text().trimmed().toInt(&ok);
                     if (!ok
                         || (model_.bitrate_kbps.has_value()
                             && *model_.bitrate_kbps == kbps)) {
                       populate_panes(model_);
                       return;
                     }
                     core::config_patch patch;
                     patch.bitrate_kbps = kbps;
                     dispatch_field(patch);
                   });

  QObject::connect(encode_scaling_,
                   &QComboBox::currentIndexChanged,
                   page,
                   [this]
                   {
                     if (loading_) {
                       return;
                     }
                     const auto value = static_cast<bitrate_source>(
                         encode_scaling_->currentData().toInt());
                     if (model_.scaling_source.has_value()
                         && *model_.scaling_source == value) {
                       return;
                     }
                     core::config_patch patch;
                     patch.scaling_source = value;
                     dispatch_field(patch);
                   });

  apply_lock_state();
}

void qt_user_interface::build_destination_pane(QWidget* page)
{
  auto* body = new QVBoxLayout(page);
  body->setContentsMargins(0, 0, 0, 0);
  body->setSpacing(12);

  auto* form = new QFormLayout();
  form->setSpacing(10);

  auto* target_row = new QWidget(page);
  auto* target = new QHBoxLayout(target_row);
  target->setContentsMargins(0, 0, 0, 0);
  target->setSpacing(8);
  destination_address_ = new QLineEdit(target_row);
  destination_address_->setObjectName(QStringLiteral("destinationAddress"));
  destination_chip_ = new QLabel(target_row);
  destination_chip_->setObjectName(QStringLiteral("destinationChip"));
  destination_chip_->setVisible(false);
  target->addWidget(destination_address_, 1);
  target->addWidget(destination_chip_);
  form->addRow(QStringLiteral("RIST target"), target_row);

  auto* chips = new QWidget(page);
  auto* chip_row = new QHBoxLayout(chips);
  chip_row->setContentsMargins(0, 0, 0, 0);
  chip_row->setSpacing(8);
  rate_chip_ = new QLabel(chips);
  rate_chip_->setObjectName(QStringLiteral("rateChip"));
  psk_chip_ = new QLabel(chips);
  psk_chip_->setObjectName(QStringLiteral("pskChip"));
  bridge_chip_ = new QLabel(chips);
  bridge_chip_->setObjectName(QStringLiteral("bridgeChip"));
  bridge_chip_->setVisible(false);
  chip_row->addWidget(rate_chip_);
  chip_row->addWidget(psk_chip_);
  chip_row->addWidget(bridge_chip_);
  chip_row->addStretch(1);
  form->addRow(chips);

  session_line_ = new QLabel(QStringLiteral("no session"), page);
  session_line_->setObjectName(QStringLiteral("sessionLine"));
  session_line_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  form->addRow(QStringLiteral("Session"), session_line_);

  body->addLayout(form);

  build_session_panel(body, page);
  build_bridge_panel(body, page);

  auto* heading = new QLabel(QStringLiteral("Advanced"), page);
  heading->setObjectName(QStringLiteral("sectionTitle"));
  body->addWidget(heading);

  auto* advanced = new QFormLayout();
  advanced->setSpacing(10);
  advanced_alignment_ = new QLineEdit(page);
  advanced_alignment_->setObjectName(QStringLiteral("advancedAlignment"));
  advanced->addRow(QStringLiteral("MPEG-TS alignment"), advanced_alignment_);
  body->addLayout(advanced);

  bond_note_ = new QLabel(QStringLiteral("The router owns the bond."), page);
  bond_note_->setObjectName(QStringLiteral("bondNote"));
  bond_note_->setVisible(false);
  body->addWidget(bond_note_);

  bond_rows_ = new QWidget(page);
  bond_rows_->setObjectName(QStringLiteral("bondRows"));
  bond_form_ = new QFormLayout(bond_rows_);
  bond_form_->setContentsMargins(0, 0, 0, 0);
  bond_form_->setSpacing(10);
  body->addWidget(bond_rows_);
  body->addStretch(1);

  QObject::connect(
      destination_address_,
      &QLineEdit::editingFinished,
      page,
      [this]
      {
        if (loading_) {
          return;
        }
        const std::string text =
            destination_address_->text().trimmed().toStdString();
        if (model_.rist_address.has_value() && *model_.rist_address == text) {
          return;
        }
        core::config_patch patch;
        patch.rist_address = text;
        dispatch_field(patch);
      });

  QObject::connect(advanced_alignment_,
                   &QLineEdit::editingFinished,
                   page,
                   [this]
                   {
                     if (loading_) {
                       return;
                     }
                     bool ok = false;
                     const int value =
                         advanced_alignment_->text().trimmed().toInt(&ok);
                     if (!ok
                         || (model_.mpegts_alignment.has_value()
                             && *model_.mpegts_alignment == value))
                     {
                       populate_panes(model_);
                       return;
                     }
                     core::config_patch patch;
                     patch.mpegts_alignment = value;
                     dispatch_field(patch);
                   });

  apply_destination_state();
}

// Destination ▸ Session: the account, the allocation and the way out of one.
void qt_user_interface::build_session_panel(QVBoxLayout* body, QWidget* page)
{
  auto* heading = new QLabel(QStringLiteral("Session"), page);
  heading->setObjectName(QStringLiteral("sectionTitle"));
  body->addWidget(heading);

  auto* form = new QFormLayout();
  form->setSpacing(10);
  backplane_url_ = new QLineEdit(page);
  backplane_url_->setObjectName(QStringLiteral("backplaneUrl"));
  backplane_url_->setPlaceholderText(
      QStringLiteral("https://backplane.example"));
  form->addRow(QStringLiteral("Backplane URL"), backplane_url_);
  session_encoder_name_ = new QLineEdit(page);
  session_encoder_name_->setObjectName(QStringLiteral("sessionEncoderName"));
  form->addRow(QStringLiteral("Encoder name"), session_encoder_name_);
  device_token_ = new QLabel(QStringLiteral("no token"), page);
  device_token_->setObjectName(QStringLiteral("deviceToken"));
  device_token_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  form->addRow(QStringLiteral("Device token"), device_token_);
  body->addLayout(form);

  auto* buttons = new QWidget(page);
  auto* row = new QHBoxLayout(buttons);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(8);
  hosted_signin_ = new QPushButton(QStringLiteral("Sign in"), buttons);
  hosted_signin_->setObjectName(QStringLiteral("hostedSignIn"));
  hosted_signout_ = new QPushButton(QStringLiteral("Sign out"), buttons);
  hosted_signout_->setObjectName(QStringLiteral("hostedSignOut"));
  hosted_allocate_ = new QPushButton(QStringLiteral("Allocate"), buttons);
  hosted_allocate_->setObjectName(QStringLiteral("hostedAllocate"));
  hosted_end_session_ = new QPushButton(QStringLiteral("End Session"), buttons);
  hosted_end_session_->setObjectName(QStringLiteral("hostedEndSession"));
  row->addWidget(hosted_signin_);
  row->addWidget(hosted_signout_);
  row->addWidget(hosted_allocate_);
  row->addWidget(hosted_end_session_);
  row->addStretch(1);
  body->addWidget(buttons);

  // The standby slate switch: on holds the slate in front of an idle session
  // (Stop Encode leaves something on air); off is a straight pass-through with
  // no slate in the pipeline. It rides the /start body's standby.enabled, so it
  // must be set before Allocate.
  hosted_standby_ =
      new QCheckBox(QStringLiteral("Standby slate when idle"), page);
  hosted_standby_->setObjectName(QStringLiteral("hostedStandby"));
  hosted_standby_->setToolTip(QStringLiteral(
      "With the slate on, a held session stays on air showing the standby "
      "picture; turning it off sends the live feed straight through with no "
      "slate. Takes effect at the next Allocate."));
  body->addWidget(hosted_standby_);

  hosted_state_line_ = new QLabel(QStringLiteral("no session"), page);
  hosted_state_line_->setObjectName(QStringLiteral("hostedState"));
  hosted_state_line_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  body->addWidget(hosted_state_line_);

  hosted_message_ = new QLabel(page);
  hosted_message_->setObjectName(QStringLiteral("hostedMessage"));
  hosted_message_->setWordWrap(true);
  body->addWidget(hosted_message_);

  QObject::connect(
      backplane_url_,
      &QLineEdit::editingFinished,
      page,
      [this]
      {
        if (loading_) {
          return;
        }
        const std::string text = backplane_url_->text().trimmed().toStdString();
        if (model_.backplane_url.has_value() && *model_.backplane_url == text) {
          return;
        }
        core::config_patch patch;
        patch.backplane_url = text;
        dispatch_field(patch);
      });

  QObject::connect(
      session_encoder_name_,
      &QLineEdit::editingFinished,
      page,
      [this]
      {
        if (loading_) {
          return;
        }
        const std::string text =
            session_encoder_name_->text().trimmed().toStdString();
        if (model_.encoder_name.has_value() && *model_.encoder_name == text) {
          return;
        }
        core::config_patch patch;
        patch.encoder_name = text;
        dispatch_field(patch);
      });

  QObject::connect(hosted_signin_,
                   &QPushButton::clicked,
                   page,
                   [this] { dispatch_hosted(core::verb::hosted_sign_in); });
  QObject::connect(hosted_signout_,
                   &QPushButton::clicked,
                   page,
                   [this] { dispatch_hosted(core::verb::hosted_sign_out); });
  QObject::connect(hosted_allocate_,
                   &QPushButton::clicked,
                   page,
                   [this] { dispatch_hosted(core::verb::hosted_allocate); });
  QObject::connect(hosted_end_session_,
                   &QPushButton::clicked,
                   page,
                   [this] { confirm_end_session(); });
  QObject::connect(hosted_standby_,
                   &QCheckBox::toggled,
                   page,
                   [this](bool checked)
                   {
                     if (loading_) {
                       return;
                     }
                     if (model_.standby_enabled.has_value()
                         && *model_.standby_enabled == checked) {
                       return;
                     }
                     core::config_patch patch;
                     patch.standby_enabled = checked;
                     dispatch_field(patch);
                   });

  apply_hosted_state();
}

// Destination ▸ Bridge: what is found, claimed, applied and calibrated here.
void qt_user_interface::build_bridge_panel(QVBoxLayout* body, QWidget* page)
{
  auto* heading = new QLabel(QStringLiteral("Bridge"), page);
  heading->setObjectName(QStringLiteral("sectionTitle"));
  body->addWidget(heading);

  auto* form = new QFormLayout();
  form->setSpacing(10);
  bridge_address_ = new QLineEdit(page);
  bridge_address_->setObjectName(QStringLiteral("bridgeAddress"));
  form->addRow(QStringLiteral("Bridge address"), bridge_address_);
  body->addLayout(form);

  auto* actions = new QWidget(page);
  auto* row = new QHBoxLayout(actions);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(8);
  bridge_find_ = new QPushButton(QStringLiteral("Find"), actions);
  bridge_find_->setObjectName(QStringLiteral("bridgeFind"));
  bridge_claim_ = new QPushButton(QStringLiteral("Claim"), actions);
  bridge_claim_->setObjectName(QStringLiteral("bridgeClaim"));
  bridge_apply_ = new QPushButton(QStringLiteral("Apply"), actions);
  bridge_apply_->setObjectName(QStringLiteral("bridgeApply"));
  bridge_calibrate_ =
      new QPushButton(QStringLiteral("Calibrate links"), actions);
  bridge_calibrate_->setObjectName(QStringLiteral("bridgeCalibrate"));
  bridge_encrypt_ = new QCheckBox(QStringLiteral("Encrypt WAN leg"), actions);
  bridge_encrypt_->setObjectName(QStringLiteral("bridgeEncrypt"));
  row->addWidget(bridge_find_);
  row->addWidget(bridge_claim_);
  row->addWidget(bridge_apply_);
  row->addWidget(bridge_calibrate_);
  row->addStretch(1);
  row->addWidget(bridge_encrypt_);
  body->addWidget(actions);

  auto* links = new QFormLayout();
  links->setSpacing(10);
  bridge_listen_ = new QLineEdit(page);
  bridge_listen_->setObjectName(QStringLiteral("bridgeListen"));
  links->addRow(QStringLiteral("Bridge listens on"), bridge_listen_);
  bridge_forward_ = new QLineEdit(page);
  bridge_forward_->setObjectName(QStringLiteral("bridgeForwardTo"));
  links->addRow(QStringLiteral("Forwards to"), bridge_forward_);
  bridge_iface_ = new QLineEdit(page);
  bridge_iface_->setObjectName(QStringLiteral("bridgeInterface"));
  links->addRow(QStringLiteral("Interface"), bridge_iface_);
  body->addLayout(links);

  bridge_state_line_ = new QLabel(QStringLiteral("no bridge found"), page);
  bridge_state_line_->setObjectName(QStringLiteral("bridgeState"));
  bridge_state_line_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  bridge_state_line_->setWordWrap(true);
  body->addWidget(bridge_state_line_);

  bridge_token_ = new QLabel(QStringLiteral("no token"), page);
  bridge_token_->setObjectName(QStringLiteral("bridgeToken"));
  bridge_token_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  body->addWidget(bridge_token_);

  QObject::connect(
      bridge_address_,
      &QLineEdit::editingFinished,
      page,
      [this]
      {
        if (loading_) {
          return;
        }
        const std::string text =
            bridge_address_->text().trimmed().toStdString();
        if (model_.bridge_address.has_value() && *model_.bridge_address == text)
        {
          return;
        }
        // A new address means the bridge found earlier is not the
        // one being pointed at.
        bridge_known_ = false;
        bridge_uid_.clear();
        apply_bridge_state();
        core::config_patch patch;
        patch.bridge_address = text;
        dispatch_field(patch);
      });

  QObject::connect(bridge_listen_,
                   &QLineEdit::editingFinished,
                   page,
                   [this]
                   {
                     if (loading_) {
                       return;
                     }
                     const std::string text =
                         bridge_listen_->text().trimmed().toStdString();
                     if (model_.bridge_listen_url.has_value()
                         && *model_.bridge_listen_url == text) {
                       return;
                     }
                     core::config_patch patch;
                     patch.bridge_listen_url = text;
                     dispatch_field(patch);
                   });

  QObject::connect(bridge_forward_,
                   &QLineEdit::editingFinished,
                   page,
                   [this]
                   {
                     if (loading_) {
                       return;
                     }
                     const std::string text =
                         bridge_forward_->text().trimmed().toStdString();
                     if (model_.bridge_forward_to.has_value()
                         && *model_.bridge_forward_to == text) {
                       return;
                     }
                     core::config_patch patch;
                     patch.bridge_forward_to = text;
                     dispatch_field(patch);
                   });

  QObject::connect(bridge_iface_,
                   &QLineEdit::editingFinished,
                   page,
                   [this]
                   {
                     if (loading_) {
                       return;
                     }
                     const std::string text =
                         bridge_iface_->text().trimmed().toStdString();
                     if (model_.bridge_interface.has_value()
                         && *model_.bridge_interface == text) {
                       return;
                     }
                     core::config_patch patch;
                     patch.bridge_interface = text;
                     dispatch_field(patch);
                   });

  QObject::connect(
      bridge_encrypt_,
      &QCheckBox::toggled,
      page,
      [this](bool on)
      {
        if (loading_) {
          return;
        }
        if (model_.encrypt_wan_leg.has_value() && *model_.encrypt_wan_leg == on)
        {
          return;
        }
        core::config_patch patch;
        patch.encrypt_wan_leg = on;
        dispatch_field(patch);
      });

  QObject::connect(bridge_find_,
                   &QPushButton::clicked,
                   page,
                   [this] { dispatch_bridge(core::verb::bridge_find); });
  QObject::connect(bridge_claim_,
                   &QPushButton::clicked,
                   page,
                   [this] { dispatch_bridge(core::verb::bridge_claim); });
  QObject::connect(bridge_apply_,
                   &QPushButton::clicked,
                   page,
                   [this] { dispatch_bridge(core::verb::bridge_apply); });
  QObject::connect(bridge_calibrate_,
                   &QPushButton::clicked,
                   page,
                   [this] { dispatch_bridge(core::verb::bridge_calibrate); });

  apply_bridge_state();
}

void qt_user_interface::set_config(const core::config_patch& current)
{
  model_ = current;
  if (window_ == nullptr) {
    return;
  }
  if (QThread::currentThread() != window_->thread()) {
    QMetaObject::invokeMethod(
        window_.get(),
        [this, current] { populate_panes(current); },
        Qt::QueuedConnection);
    return;
  }
  populate_panes(current);
}

void qt_user_interface::populate_panes(const core::config_patch& current)
{
  loading_ = true;
  if (input_source_ != nullptr && current.selected_input_mode.has_value()) {
    select_combo_data(input_source_,
                      static_cast<int>(*current.selected_input_mode));
  }
  if (input_port_ != nullptr && current.listen_port.has_value()) {
    input_port_->setText(QString::fromStdString(*current.listen_port));
  }
  if (encode_codec_ != nullptr && current.selected_codec.has_value()) {
    select_combo_data(encode_codec_, static_cast<int>(*current.selected_codec));
  }
  if (encode_encoder_ != nullptr && current.selected_encoder.has_value()) {
    select_combo_data(encode_encoder_,
                      static_cast<int>(*current.selected_encoder));
  }
  if (encode_bitrate_ != nullptr && current.bitrate_kbps.has_value()) {
    encode_bitrate_->setText(QString::number(*current.bitrate_kbps));
  }
  if (encode_scaling_ != nullptr && current.scaling_source.has_value()) {
    select_combo_data(encode_scaling_,
                      static_cast<int>(*current.scaling_source));
  }
  if (destination_address_ != nullptr && current.rist_address.has_value()) {
    destination_address_->setText(
        QString::fromStdString(*current.rist_address));
  }
  if (advanced_alignment_ != nullptr && current.mpegts_alignment.has_value()) {
    advanced_alignment_->setText(QString::number(*current.mpegts_alignment));
  }
  if (backplane_url_ != nullptr) {
    backplane_url_->setText(
        QString::fromStdString(current.backplane_url.value_or(std::string {})));
  }
  if (session_encoder_name_ != nullptr) {
    session_encoder_name_->setText(
        QString::fromStdString(current.encoder_name.value_or(std::string {})));
  }
  if (bridge_address_ != nullptr) {
    bridge_address_->setText(QString::fromStdString(
        current.bridge_address.value_or(std::string {})));
  }
  if (bridge_listen_ != nullptr) {
    bridge_listen_->setText(QString::fromStdString(
        current.bridge_listen_url.value_or(std::string {})));
  }
  if (bridge_forward_ != nullptr) {
    bridge_forward_->setText(QString::fromStdString(
        current.bridge_forward_to.value_or(std::string {})));
  }
  if (bridge_iface_ != nullptr) {
    bridge_iface_->setText(QString::fromStdString(
        current.bridge_interface.value_or(std::string {})));
  }
  if (bridge_encrypt_ != nullptr) {
    bridge_encrypt_->setChecked(current.encrypt_wan_leg.value_or(false));
  }
  if (hosted_standby_ != nullptr) {
    hosted_standby_->setChecked(current.standby_enabled.value_or(true));
  }
  loading_ = false;
  rebuild_bond_rows();
  if (uplinks_dialog_ != nullptr) {
    rebuild_uplink_rows();
  }
}

// Every chip here is derived from the status document; none is a setting.
void qt_user_interface::apply_destination_state()
{
  if (destination_chip_ == nullptr) {
    return;
  }
  if (destination_from_backplane_) {
    destination_address_->setReadOnly(true);
    destination_address_->setEnabled(true);
    destination_address_->setToolTip(
        QStringLiteral("The allocation chose this destination."));
    destination_chip_->setText(QStringLiteral("set by the backplane"));
    destination_chip_->setVisible(true);
  } else {
    destination_address_->setReadOnly(false);
    destination_address_->setEnabled(session_idle_);
    destination_address_->setToolTip(
        session_idle_
            ? QString()
            : QStringLiteral("Stop the session to change this setting."));
    destination_chip_->clear();
    destination_chip_->setVisible(false);
  }

  rate_chip_->setText(rate_owner_ == "remote_oob"
                          ? QStringLiteral("rate: receiver")
                          : QStringLiteral("rate: local"));
  psk_chip_->setText(psk_state_ == "set" ? QStringLiteral("key set")
                                         : QStringLiteral("no key"));
  if (session_id_.empty()) {
    session_line_->setText(QStringLiteral("no session"));
  } else {
    QString line = QString::fromStdString(session_state_);
    if (!encoder_name_.empty()) {
      line += QStringLiteral(" · ") + QString::fromStdString(encoder_name_);
    }
    session_line_->setText(line);
  }
  bridge_chip_->setText(bridge_present_ ? QStringLiteral("bridge present")
                                        : QString());
  bridge_chip_->setVisible(bridge_present_);
  if (hosted_state_line_ != nullptr) {
    if (session_id_.empty()) {
      hosted_state_line_->setText(QStringLiteral("no session"));
    } else {
      QString line = QString::fromStdString(session_state_);
      if (!line.isEmpty()) {
        line += QStringLiteral(" · ");
      }
      hosted_state_line_->setText(line + QString::fromStdString(session_id_));
    }
  }
}

// A bridged session has no bond rows: the router owns the bond.
void qt_user_interface::rebuild_bond_rows()
{
  if (bond_form_ == nullptr) {
    return;
  }
  const bool was_loading = loading_;
  loading_ = true;
  bond_edits_.clear();
  while (bond_form_->rowCount() > 0) {
    bond_form_->removeRow(0);
  }
  bond_rows_->setVisible(!bridge_present_);
  bond_note_->setVisible(bridge_present_);
  if (!bridge_present_ && model_.uplinks.has_value()) {
    for (const core::leg_weight& leg : *model_.uplinks) {
      auto* edit = new QLineEdit(bond_rows_);
      edit->setObjectName(QStringLiteral("bondWeight"));
      edit->setProperty("leg", QString::fromStdString(leg.name));
      edit->setText(QString::number(leg.fixed_weight.value_or(0)));
      edit->setEnabled(session_idle_);
      edit->setToolTip(
          session_idle_
              ? QString()
              : QStringLiteral("Stop the session to change this setting."));
      const std::string name = leg.name;
      QObject::connect(
          edit,
          &QLineEdit::editingFinished,
          edit,
          [this, edit, name]
          {
            if (loading_) {
              return;
            }
            bool ok = false;
            const int weight = edit->text().trimmed().toInt(&ok);
            if (!ok || weight < 1) {
              populate_panes(model_);
              return;
            }
            if (model_.uplinks.has_value()) {
              for (const core::leg_weight& current : *model_.uplinks) {
                if (current.name == name && current.fixed_weight == weight) {
                  return;
                }
              }
            }
            core::config_patch patch;
            patch.uplinks.emplace();
            patch.uplinks->push_back({name, weight});
            dispatch_field(patch);
          });
      bond_form_->addRow(QString::fromStdString(leg.name), edit);
      bond_edits_.push_back(edit);
    }
  }
  loading_ = was_loading;
}

// One field per patch, through the table; a refusal puts the widget back.
auto qt_user_interface::dispatch_field(const core::config_patch& patch) -> bool
{
  if (loading_ || commands_ == nullptr) {
    return false;
  }
  const bool accepted = commands_->dispatch(
      {core::verb::apply_config_patch, core::config_patch_to_json(patch)});
  if (!accepted) {
    populate_panes(model_);
  }
  return accepted;
}

// The session's rules, reflected: the pane never re-enforces them.
void qt_user_interface::apply_lock_state()
{
  const bool idle = session_idle_;
  const QString fixed =
      QStringLiteral("Stop the session to change this setting.");
  QWidget* const fixed_fields[] = {input_source_,
                                   input_port_,
                                   encode_codec_,
                                   encode_encoder_,
                                   encode_scaling_,
                                   advanced_alignment_,
                                   backplane_url_,
                                   session_encoder_name_};
  for (QWidget* field : fixed_fields) {
    if (field != nullptr) {
      field->setEnabled(idle);
      field->setToolTip(idle ? QString() : fixed);
    }
  }
  for (QLineEdit* edit : bond_edits_) {
    edit->setEnabled(idle);
    edit->setToolTip(idle ? QString() : fixed);
  }
  // The bridge link fields and the WAN leg are pre-session settings too.
  for (QWidget* field : {static_cast<QWidget*>(bridge_listen_),
                         static_cast<QWidget*>(bridge_forward_),
                         static_cast<QWidget*>(bridge_iface_),
                         static_cast<QWidget*>(bridge_encrypt_)})
  {
    if (field != nullptr) {
      field->setEnabled(idle);
      field->setToolTip(idle ? QString() : fixed);
    }
  }
  if (uplinks_dialog_ != nullptr) {
    if (uplink_add_button_ != nullptr) {
      uplink_add_button_->setEnabled(idle);
      uplink_add_button_->setToolTip(idle ? QString() : fixed);
    }
    rebuild_uplink_rows();
  }
  if (encode_bitrate_ != nullptr) {
    const bool locked = !idle && rate_owner_ != "local";
    encode_bitrate_->setEnabled(!locked);
    encode_bitrate_->setToolTip(
        locked ? QStringLiteral("The receiver sets the rate while streaming "
                                "(rate_owner is not local).")
               : QString());
  }
}

void qt_user_interface::set_encode_state(const std::string& text,
                                         bool is_failed)
{
  if (state_chip_ == nullptr) {
    return;
  }
  QMetaObject::invokeMethod(
      state_chip_,
      [this, is_failed]
      {
        chip_failed_ = is_failed;
        state_chip_->setProperty("failed", is_failed);
        state_chip_->style()->unpolish(state_chip_);
        state_chip_->style()->polish(state_chip_);
      },
      Qt::QueuedConnection);
}

void qt_user_interface::set_status(const core::status_snapshot& status)
{
  if (window_ == nullptr) {
    return;
  }
  std::vector<std::string> legs;
  legs.reserve(status.peers.size());
  for (const core::peer_row& peer : status.peers) {
    std::string leg =
        peer.leg.empty() ? peer.peer : peer.peer + " · " + peer.leg;
    leg += " · " + std::to_string(peer.sent) + " pkt · "
        + std::to_string(peer.retransmitted) + " retx";
    legs.push_back(std::move(leg));
  }
  set_link_peers(legs);

  const core::status_snapshot sample = status;
  QMetaObject::invokeMethod(
      window_.get(),
      [this, sample]
      {
        tile_bandwidth_->setText(QStringLiteral("%1 Mbps").arg(
            static_cast<double>(sample.bandwidth_kbps) / 1000.0, 0, 'f', 2));
        tile_quality_->setText(QStringLiteral("%1 %").arg(sample.quality_pct));
        tile_rtt_->setText(QStringLiteral("%1 ms").arg(sample.rtt_ms));
        tile_packets_->setText(
            QString::number(static_cast<qulonglong>(sample.packets_sum)));
        tile_retransmit_->setText(
            QString::number(static_cast<qulonglong>(sample.retransmitted_sum)));
        // The status document is the only place the session state is read.
        state_chip_->setText(QString::fromStdString(sample.state_text));
        state_chip_->setProperty("failed",
                                 sample.state == core::link_state::failed);
        state_chip_->style()->unpolish(state_chip_);
        state_chip_->style()->polish(state_chip_);
        session_idle_ = sample.state == core::link_state::idle;
        state_ = sample.state;
        rate_owner_ = sample.rate_owner;
        destination_from_backplane_ = sample.destination_from_backplane;
        session_id_ = sample.session_id;
        session_state_ = sample.session_state;
        psk_state_ = sample.psk_state;
        encoder_name_ = sample.encoder_name;
        const bool was_bridged = bridge_present_;
        bridge_present_ = sample.bridge_present;
        apply_action_state(state_);
        apply_lock_state();
        apply_destination_state();
        if (was_bridged != bridge_present_) {
          rebuild_bond_rows();
        }
      },
      Qt::QueuedConnection);
}

void qt_user_interface::set_link_peers(const std::vector<std::string>& rows)
{
  if (peers_ == nullptr) {
    return;
  }
  const std::vector<std::string> legs = rows;
  QMetaObject::invokeMethod(
      peers_,
      [this, legs]
      {
        peers_->clearSpans();
        if (legs.empty()) {
          peers_->setRowCount(1);
          auto* hint =
              new QTableWidgetItem(QStringLiteral("No legs reported yet."));
          peers_->setItem(0, 0, hint);
          peers_->setSpan(0, 0, 1, peers_->columnCount());
          // Narrower than this and the table scrolls instead of eliding.
          const QFontMetrics metrics(peers_->font());
          peers_->horizontalHeader()->setMinimumSectionSize(
              metrics.horizontalAdvance(hint->text()) + 24);
          return;
        }
        peers_->setRowCount(static_cast<int>(legs.size()));
        for (int i = 0; i < peers_->rowCount(); ++i) {
          peers_->setItem(i,
                          0,
                          new QTableWidgetItem(QString::fromStdString(
                              legs[static_cast<std::size_t>(i)])));
        }
      },
      Qt::QueuedConnection);
}

void qt_user_interface::set_adapter_roster(
    const std::vector<ui_adapter>& adapters)
{
  if (window_ == nullptr) {
    return;
  }
  const std::vector<ui_adapter> roster = adapters;
  QMetaObject::invokeMethod(
      window_.get(),
      [this, roster]
      {
        adapters_ = roster;
        if (uplink_adapter_ != nullptr) {
          const QString keep = uplink_adapter_->currentData().toString();
          uplink_adapter_->clear();
          for (const ui_adapter& adapter : adapters_) {
            uplink_adapter_->addItem(
                QStringLiteral("%1  (%2)")
                    .arg(QString::fromStdString(adapter.name),
                         QString::fromStdString(adapter.ipv4)),
                QString::fromStdString(adapter.name));
          }
          if (!keep.isEmpty()) {
            select_combo_data(uplink_adapter_, uplink_adapter_->findData(keep));
          }
        }
      },
      Qt::QueuedConnection);
}

void qt_user_interface::set_uplinks_allowed(bool allowed, std::string reason)
{
  if (uplinks_button_ == nullptr) {
    return;
  }
  const QString tip = QString::fromStdString(reason);
  QMetaObject::invokeMethod(
      uplinks_button_,
      [this, allowed, tip]
      {
        uplinks_button_->setEnabled(allowed);
        uplinks_button_->setToolTip(tip);
      },
      Qt::QueuedConnection);
}

void qt_user_interface::transport_log_append(const std::string& msg) const
{
  append_line(transport_log_, msg);
}

void qt_user_interface::encode_log_append(const std::string& msg) const
{
  append_line(encode_log_, msg);
}

int qt_user_interface::run_ui()
{
  return app_ != nullptr ? app_->exec() : 0;
}

void qt_user_interface::request_close()
{
  if (window_ != nullptr) {
    window_->close();
  }
}

void qt_user_interface::set_input_status(const std::string& text)
{
  if (input_status_line_ == nullptr) {
    return;
  }
  const QString line = QString::fromStdString(text);
  QMetaObject::invokeMethod(
      input_status_line_,
      [this, line] { input_status_line_->setText(line); },
      Qt::QueuedConnection);
}

void qt_user_interface::set_bridge_discovered(const std::string& uid,
                                              const std::string& address,
                                              const std::string& text,
                                              bool is_error)
{
  if (window_ == nullptr) {
    return;
  }
  const QString line = QString::fromStdString(text);
  const QString addr = QString::fromStdString(address);
  const std::string found = uid;
  QMetaObject::invokeMethod(
      window_.get(),
      [this, found, addr, line, is_error]
      {
        if (!found.empty()) {
          bridge_uid_ = found;
          bridge_known_ = true;
        }
        if (!addr.isEmpty() && bridge_address_ != nullptr) {
          loading_ = true;
          bridge_address_->setText(addr);
          loading_ = false;
        }
        set_bridge_state_line(line, is_error);
        bridge_busy_ = false;
        apply_bridge_state();
      },
      Qt::QueuedConnection);
}

// The value is dropped on the calling thread; only the fact of a token crosses.
void qt_user_interface::set_bridge_token(const std::string& token)
{
  if (window_ == nullptr) {
    return;
  }
  const bool present = !token.empty();
  QMetaObject::invokeMethod(
      window_.get(),
      [this, present]
      {
        bridge_token_set_ = present;
        bridge_busy_ = false;
        apply_bridge_state();
      },
      Qt::QueuedConnection);
}

void qt_user_interface::set_bridge_message(const std::string& text,
                                           bool is_error)
{
  if (window_ == nullptr) {
    return;
  }
  const QString line = QString::fromStdString(text);
  QMetaObject::invokeMethod(
      window_.get(),
      [this, line, is_error]
      {
        set_bridge_state_line(line, is_error);
        bridge_busy_ = false;
        apply_bridge_state();
      },
      Qt::QueuedConnection);
}

// The verdict becomes the Status pane's tile; a measurement taken while idle
// predates whatever session starts next.
void qt_user_interface::set_bridge_calibration(const std::string& text,
                                               bool is_error)
{
  if (tile_calibration_ == nullptr) {
    return;
  }
  const QString verdict = QString::fromStdString(text);
  QMetaObject::invokeMethod(
      tile_calibration_,
      [this, verdict, is_error]
      {
        calibration_before_session_ = session_idle_;
        if (verdict.isEmpty()) {
          tile_calibration_->setText(QStringLiteral("no calibration"));
        } else {
          tile_calibration_->setText(
              calibration_before_session_
                  ? verdict + QStringLiteral(" \u00b7 before this session")
                  : verdict + QStringLiteral(" \u00b7 during the session"));
        }
        tile_calibration_->setProperty("failed", is_error);
        tile_calibration_->style()->unpolish(tile_calibration_);
        tile_calibration_->style()->polish(tile_calibration_);
        bridge_busy_ = false;
        apply_bridge_state();
      },
      Qt::QueuedConnection);
}

void qt_user_interface::set_bridge_calibrate_enabled(bool on)
{
  if (window_ == nullptr) {
    return;
  }
  QMetaObject::invokeMethod(
      window_.get(),
      [this, on]
      {
        bridge_calibrate_enabled_ = on;
        apply_bridge_state();
      },
      Qt::QueuedConnection);
}

void qt_user_interface::set_bridge_state_line(const QString& text,
                                              bool is_error)
{
  if (bridge_state_line_ == nullptr) {
    return;
  }
  bridge_state_line_->setText(text);
  bridge_state_line_->setProperty("failed", is_error);
  bridge_state_line_->style()->unpolish(bridge_state_line_);
  bridge_state_line_->style()->polish(bridge_state_line_);
}

// What the orchestrator's last word allows; the pane adds no rule of its own.
void qt_user_interface::apply_bridge_state()
{
  if (bridge_find_ == nullptr) {
    return;
  }
  bridge_token_->setText(bridge_token_set_ ? QStringLiteral("pair token set")
                                           : QStringLiteral("no token"));
  auto allow = [](QPushButton* button, bool on, const QString& why)
  {
    button->setEnabled(on);
    button->setToolTip(on ? QString() : why);
  };
  const QString busy = QStringLiteral("A bridge request is already running.");
  allow(bridge_find_, !bridge_busy_, busy);
  allow(bridge_claim_,
        bridge_known_ && !bridge_token_set_ && !bridge_busy_,
        !bridge_known_
            ? QStringLiteral("Find the bridge first.")
            : (bridge_token_set_
                   ? QStringLiteral("Already claimed by this encoder.")
                   : busy));
  allow(bridge_apply_,
        bridge_known_ && bridge_token_set_ && !bridge_busy_,
        !bridge_known_ ? QStringLiteral("Find the bridge first.")
                       : (!bridge_token_set_
                              ? QStringLiteral("Claim the bridge first - no "
                                               "pair token held.")
                              : busy));
  // DT-28: set_bridge_calibrate_enabled already answers the pre-start rule.
  allow(bridge_calibrate_,
        bridge_calibrate_enabled_,
        QStringLiteral("Calibration is a pre-start action: stop the stream "
                       "to calibrate."));
}

// Every action here is long-running: go down now, and the next report lifts it.
void qt_user_interface::dispatch_bridge(core::verb id)
{
  if (commands_ == nullptr) {
    return;
  }
  bridge_busy_ = true;
  apply_bridge_state();
  if (!commands_->dispatch({id, {}})) {
    bridge_busy_ = false;
    apply_bridge_state();
  }
}

// The state document's word alone decides these two; a click does not.
void qt_user_interface::apply_action_state(core::link_state state)
{
  if (action_start_ == nullptr || action_stop_ == nullptr) {
    return;
  }
  auto allow = [](QPushButton* button, bool on, const QString& why)
  {
    button->setEnabled(on);
    button->setToolTip(on ? QString() : why);
  };
  switch (state) {
    case core::link_state::idle:
      allow(action_start_, true, QString());
      allow(action_stop_, false, QStringLiteral("Nothing is running."));
      break;
    case core::link_state::starting:
      allow(action_start_, false, QStringLiteral("Starting…"));
      // A start in flight can be abandoned: the session permits a stop.
      action_stop_->setEnabled(true);
      action_stop_->setToolTip(QStringLiteral("Cancel the start."));
      break;
    case core::link_state::streaming:
      allow(action_start_, false, QStringLiteral("Already streaming."));
      allow(action_stop_, true, QString());
      break;
    case core::link_state::stopping:
      // session::stop refuses a second one, so neither button may offer it.
      allow(action_start_, false, QStringLiteral("Stopping…"));
      allow(action_stop_, false, QStringLiteral("Stopping…"));
      break;
    case core::link_state::failed:
      allow(action_start_, true, QString());
      allow(action_stop_, false, QStringLiteral("Nothing is running."));
      break;
  }
}

// A refused dispatch says why; the buttons stay as the state has them.
void qt_user_interface::dispatch_action(core::verb id)
{
  if (commands_ == nullptr) {
    return;
  }
  const bool accepted = commands_->dispatch({id, {}});
  if (!accepted && status_message_ != nullptr) {
    status_message_->setText(
        id == core::verb::start
            ? QStringLiteral("Start refused: the session did not take the "
                             "command.")
            : QStringLiteral("Stop refused: the session did not take the "
                             "command."));
  }
  apply_action_state(state_);
}

void qt_user_interface::set_upload_calibration(const std::string&, bool) {}

void qt_user_interface::set_upload_calibrate_enabled(bool) {}

void qt_user_interface::refresh_uplinks_label() {}

void qt_user_interface::set_hosted_state(const std::string& text, bool is_error)
{
  if (hosted_message_ == nullptr) {
    return;
  }
  const QString line = QString::fromStdString(text);
  QMetaObject::invokeMethod(
      hosted_message_,
      [this, line, is_error]
      {
        hosted_busy_ = false;
        hosted_message_->setText(line);
        hosted_message_->setProperty("failed", is_error);
        hosted_message_->style()->unpolish(hosted_message_);
        hosted_message_->style()->polish(hosted_message_);
        apply_hosted_state();
      },
      Qt::QueuedConnection);
}

// The value is dropped here; only the fact of a token crosses to the widgets.
void qt_user_interface::set_hosted_token(const std::string& token)
{
  if (device_token_ == nullptr) {
    return;
  }
  const bool present = !token.empty();
  QMetaObject::invokeMethod(
      device_token_,
      [this, present]
      {
        hosted_token_set_ = present;
        hosted_busy_ = false;
        apply_hosted_state();
      },
      Qt::QueuedConnection);
}

void qt_user_interface::set_hosted_session_held(bool held)
{
  if (hosted_end_session_ == nullptr) {
    return;
  }
  QMetaObject::invokeMethod(
      hosted_end_session_,
      [this, held]
      {
        hosted_held_ = held;
        hosted_busy_ = false;
        apply_hosted_state();
      },
      Qt::QueuedConnection);
}

// What the orchestrator's last word allows; the pane adds no rule of its own.
void qt_user_interface::apply_hosted_state()
{
  if (hosted_signin_ == nullptr) {
    return;
  }
  device_token_->setText(hosted_token_set_ ? QStringLiteral("device token set")
                                           : QStringLiteral("no token"));
  auto allow = [](QPushButton* button, bool on, const QString& why)
  {
    button->setEnabled(on);
    button->setToolTip(on ? QString() : why);
  };

  if (hosted_busy_) {
    for (QPushButton* button : {hosted_signin_,
                                hosted_signout_,
                                hosted_allocate_,
                                hosted_end_session_})
    {
      button->setEnabled(false);
      button->setToolTip(
          QStringLiteral("A hosted request is already running."));
    }
    return;
  }
  const QString in_session = QStringLiteral("End the session first.");
  allow(hosted_signin_,
        !hosted_token_set_ && !hosted_held_,
        hosted_held_ ? in_session : QStringLiteral("Already signed in."));
  allow(hosted_signout_,
        hosted_token_set_ && !hosted_held_,
        hosted_held_ ? in_session : QStringLiteral("Not signed in."));
  allow(hosted_allocate_,
        hosted_token_set_ && !hosted_held_,
        hosted_held_ ? in_session : QStringLiteral("Sign in first."));
  allow(
      hosted_end_session_, hosted_held_, QStringLiteral("No session is held."));
}

// Every action here is long-running: go down now, and the next state lifts it.
void qt_user_interface::dispatch_hosted(core::verb id)
{
  if (commands_ == nullptr) {
    return;
  }
  hosted_busy_ = true;
  apply_hosted_state();
  if (!commands_->dispatch({id, {}})) {
    hosted_busy_ = false;
    apply_hosted_state();
  }
}

// The one action that cannot be undone asks first, and names what it ends.
void qt_user_interface::confirm_end_session()
{
  if (window_ == nullptr || hosted_end_session_ == nullptr || hosted_busy_) {
    return;
  }
  auto* box = new QMessageBox(window_.get());
  box->setObjectName(QStringLiteral("endSessionConfirm"));
  box->setIcon(QMessageBox::Warning);
  box->setWindowTitle(QStringLiteral("End session"));
  const QString id = QString::fromStdString(session_id_);
  box->setText(id.isEmpty()
                   ? QStringLiteral("End this session? It stops the stream and "
                                    "deallocates it; it cannot be undone.")
                   : QStringLiteral("End session %1? It stops the stream and "
                                    "deallocates it; it cannot be undone.")
                         .arg(id));
  auto* end =
      box->addButton(QStringLiteral("End Session"), QMessageBox::AcceptRole);
  end->setObjectName(QStringLiteral("endSessionConfirmAccept"));
  auto* cancel =
      box->addButton(QStringLiteral("Cancel"), QMessageBox::RejectRole);
  cancel->setObjectName(QStringLiteral("endSessionConfirmCancel"));
  box->setDefaultButton(cancel);
  box->setEscapeButton(cancel);
  QObject::connect(cancel, &QPushButton::clicked, box, &QDialog::reject);
  QObject::connect(end,
                   &QPushButton::clicked,
                   box,
                   [this, box]
                   {
                     box->accept();
                     dispatch_hosted(core::verb::hosted_end_session);
                   });
  QObject::connect(box, &QDialog::finished, box, &QObject::deleteLater);
  box->open();
}

void qt_user_interface::set_stream_stopped() {}

void qt_user_interface::set_encoder_target(const std::string&) {}

void qt_user_interface::set_session_psk(const std::string&, int) {}

void qt_user_interface::set_wan_telemetry(int, int) {}

void qt_user_interface::set_hosted_ids(long, long) {}

void qt_user_interface::add_ndi_choices(const std::vector<std::string>&) {}

void qt_user_interface::clear_ndi_choices() {}

void qt_user_interface::set_ndi_available(bool) {}

// The picker: a modal that edits the bond one leg per patch. A bridged session
// sends one link, so the router owns the bond and this door is shut too.
void qt_user_interface::edit_uplinks()
{
  if (window_ == nullptr) {
    return;
  }
  if (bridge_present_) {
    if (status_message_ != nullptr) {
      status_message_->setText(
          QStringLiteral("Bonding belongs to the router: a bridged session "
                         "sends one link from this encoder."));
    }
    return;
  }
  if (uplinks_dialog_ != nullptr) {
    uplinks_dialog_->raise();
    return;
  }

  auto* dialog = new QDialog(window_.get());
  dialog->setObjectName(QStringLiteral("uplinksDialog"));
  dialog->setWindowTitle(QStringLiteral("Bond uplinks"));
  dialog->setModal(true);
  auto* column = new QVBoxLayout(dialog);

  auto* chooser = new QHBoxLayout();
  uplink_adapter_ = new QComboBox(dialog);
  uplink_adapter_->setObjectName(QStringLiteral("uplinkAdapter"));
  for (const ui_adapter& adapter : adapters_) {
    uplink_adapter_->addItem(QStringLiteral("%1  (%2)")
                                 .arg(QString::fromStdString(adapter.name),
                                      QString::fromStdString(adapter.ipv4)),
                             QString::fromStdString(adapter.name));
  }
  uplink_add_weight_ = new QLineEdit(QStringLiteral("100"), dialog);
  uplink_add_weight_->setObjectName(QStringLiteral("uplinkAddWeight"));
  uplink_add_button_ = new QPushButton(QStringLiteral("Add"), dialog);
  uplink_add_button_->setObjectName(QStringLiteral("uplinkAdd"));
  uplink_add_button_->setEnabled(session_idle_);
  uplink_add_button_->setToolTip(
      session_idle_ ? QString()
                    : QStringLiteral("Stop the session to change this."));
  chooser->addWidget(uplink_adapter_, 1);
  chooser->addWidget(uplink_add_weight_);
  chooser->addWidget(uplink_add_button_);
  column->addLayout(chooser);

  auto* hint = new QLabel(QStringLiteral("One leg per adapter, all to the same "
                                         "host and port."),
                          dialog);
  hint->setWordWrap(true);
  column->addWidget(hint);

  uplink_rows_host_ = new QWidget(dialog);
  uplink_rows_ = new QVBoxLayout(uplink_rows_host_);
  uplink_rows_->setContentsMargins(0, 0, 0, 0);
  column->addWidget(uplink_rows_host_, 1);

  auto* buttons = new QHBoxLayout();
  auto* measure = new QPushButton(QStringLiteral("Measure all"), dialog);
  measure->setObjectName(QStringLiteral("uplinkMeasureAll"));
  measure->setToolTip(
      QStringLiteral("Probe each uplink in turn and set the bond weights"));
  measure->setEnabled(static_cast<bool>(measure_all_));
  auto* done = new QPushButton(QStringLiteral("Done"), dialog);
  done->setObjectName(QStringLiteral("uplinkDone"));
  buttons->addWidget(measure);
  buttons->addStretch(1);
  buttons->addWidget(done);
  column->addLayout(buttons);

  uplinks_dialog_ = dialog;
  rebuild_uplink_rows();

  QObject::connect(uplink_add_button_,
                   &QPushButton::clicked,
                   dialog,
                   [this] { add_uplink_leg(); });
  QObject::connect(done,
                   &QPushButton::clicked,
                   dialog,
                   [this]
                   {
                     if (uplinks_dialog_ != nullptr) {
                       uplinks_dialog_->hide();
                       uplinks_dialog_->deleteLater();
                       uplinks_dialog_ = nullptr;
                       uplink_rows_ = nullptr;
                       uplink_rows_host_ = nullptr;
                       uplink_adapter_ = nullptr;
                       uplink_add_weight_ = nullptr;
                       uplink_add_button_ = nullptr;
                     }
                   });
  QObject::connect(
      measure, &QPushButton::clicked, dialog, [this] { measure_uplinks(); });
  dialog->open();
}

// One row per leg: its name, an editable weight and the way to drop it.
void qt_user_interface::rebuild_uplink_rows()
{
  if (uplink_rows_ == nullptr) {
    return;
  }
  while (QLayoutItem* item = uplink_rows_->takeAt(0)) {
    if (QWidget* widget = item->widget()) {
      widget->deleteLater();
    }
    delete item;
  }
  if (!model_.uplinks.has_value()) {
    return;
  }
  const QString locked = QStringLiteral("Stop the session to change this.");
  for (const core::leg_weight& leg : *model_.uplinks) {
    auto* row = new QWidget(uplink_rows_host_);
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(0, 0, 0, 0);
    line->setSpacing(8);
    auto* name = new QLabel(QString::fromStdString(leg.name), row);
    auto* weight = new QLineEdit(row);
    weight->setObjectName(QStringLiteral("uplinkWeight"));
    weight->setProperty("leg", QString::fromStdString(leg.name));
    weight->setText(QString::number(leg.fixed_weight.value_or(1)));
    weight->setEnabled(session_idle_);
    weight->setToolTip(session_idle_ ? QString() : locked);
    auto* remove = new QPushButton(QStringLiteral("Remove"), row);
    remove->setObjectName(QStringLiteral("uplinkRemove"));
    remove->setProperty("leg", QString::fromStdString(leg.name));
    remove->setEnabled(session_idle_);
    remove->setToolTip(session_idle_ ? QString() : locked);
    line->addWidget(name, 1);
    line->addWidget(weight);
    line->addWidget(remove);
    uplink_rows_->addWidget(row);

    const std::string leg_name = leg.name;
    QObject::connect(
        weight,
        &QLineEdit::editingFinished,
        row,
        [this, weight, leg_name]
        {
          if (loading_) {
            return;
          }
          bool ok = false;
          const int value = weight->text().trimmed().toInt(&ok);
          if (!ok || value < 1) {
            populate_panes(model_);
            return;
          }
          if (model_.uplinks.has_value()) {
            for (const core::leg_weight& current : *model_.uplinks) {
              if (current.name == leg_name && current.fixed_weight == value) {
                return;
              }
            }
          }
          core::config_patch patch;
          patch.uplinks.emplace();
          patch.uplinks->push_back({leg_name, value});
          dispatch_field(patch);
        });
    QObject::connect(remove,
                     &QPushButton::clicked,
                     row,
                     [this, leg_name] { remove_uplink_leg(leg_name); });
  }
}

// A weight present sets or adds; a name alone removes.
void qt_user_interface::add_uplink_leg()
{
  if (!session_idle_ || uplink_adapter_ == nullptr
      || uplink_adapter_->currentIndex() < 0)
  {
    return;
  }
  const std::string name =
      uplink_adapter_->currentData().toString().toStdString();
  bool ok = false;
  const int weight = uplink_add_weight_ != nullptr
      ? uplink_add_weight_->text().trimmed().toInt(&ok)
      : 100;
  if (name.empty() || !ok || weight < 1) {
    return;
  }
  core::config_patch patch;
  patch.uplinks.emplace();
  patch.uplinks->push_back({name, weight});
  dispatch_field(patch);
}

void qt_user_interface::remove_uplink_leg(const std::string& name)
{
  core::config_patch patch;
  patch.uplinks.emplace();
  patch.uplinks->emplace_back(name, std::nullopt);
  dispatch_field(patch);
}

// The pane behind the dialog carries the progress, so it closes first.
void qt_user_interface::measure_uplinks()
{
  if (!measure_all_) {
    return;
  }
  if (uplinks_dialog_ != nullptr) {
    uplinks_dialog_->hide();
    uplinks_dialog_->deleteLater();
    uplinks_dialog_ = nullptr;
    uplink_rows_ = nullptr;
    uplink_rows_host_ = nullptr;
    uplink_adapter_ = nullptr;
    uplink_add_weight_ = nullptr;
    uplink_add_button_ = nullptr;
  }
  measure_all_();
}

void qt_user_interface::lock() {}

void qt_user_interface::unlock() {}
