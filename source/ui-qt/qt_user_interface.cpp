// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <QAbstractItemView>
#include <QApplication>
#include <QButtonGroup>
#include <QComboBox>
#include <QDialog>
#include <QFile>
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

#ifndef OB_UI_QT
#  error "the Qt front end is built only into the OB_UI=qt target"
#endif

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
  edit->setReadOnly(true);
  edit->setLineWrapMode(QPlainTextEdit::NoWrap);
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
  header->addWidget(title);
  header->addWidget(subtitle);
  header->addStretch(1);
  header->addWidget(state_chip_);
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
  status_body->addWidget(tiles);

  peers_ = new QTableWidget(0, 1, status_page);
  peers_->setObjectName(QStringLiteral("peers"));
  peers_->horizontalHeader()->setVisible(false);
  peers_->verticalHeader()->setVisible(false);
  peers_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  peers_->setSelectionMode(QAbstractItemView::NoSelection);
  peers_->setFocusPolicy(Qt::NoFocus);
  peers_->setShowGrid(false);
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
      {"JPEG XS", input_mode::jpegxs_capture},
  };
  for (const named_source& source : sources) {
    input_source_->addItem(QString::fromUtf8(source.label),
                           static_cast<int>(source.mode));
  }
  form->addRow(QStringLiteral("Source"), input_source_);

  input_port_ = new QLineEdit(page);
  input_port_->setObjectName(QStringLiteral("inputPort"));
  form->addRow(QStringLiteral("Listen port"), input_port_);

  input_capture_ = new QComboBox(page);
  input_capture_->setObjectName(QStringLiteral("inputCapture"));
  form->addRow(QStringLiteral("Capture device"), input_capture_);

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

  QObject::connect(input_capture_,
                   &QComboBox::currentIndexChanged,
                   page,
                   [this]
                   {
                     if (loading_ || input_capture_->currentIndex() < 0) {
                       return;
                     }
                     const std::string address =
                         input_capture_->currentData().toString().toStdString();
                     if (address.empty()
                         || (model_.capture_address.has_value()
                             && *model_.capture_address == address))
                     {
                       return;
                     }
                     core::config_patch patch;
                     patch.capture_address = address;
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

  apply_hosted_state();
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
  if (input_capture_ != nullptr && current.capture_address.has_value()) {
    const QString address = QString::fromStdString(*current.capture_address);
    int index = input_capture_->findData(address);
    if (index < 0) {
      const QString label = current.capture_name.has_value()
          ? QString::fromStdString(*current.capture_name)
          : address;
      input_capture_->addItem(label, address);
      index = input_capture_->count() - 1;
    }
    input_capture_->setCurrentIndex(index);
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
  loading_ = false;
  rebuild_bond_rows();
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
void qt_user_interface::dispatch_field(const core::config_patch& patch)
{
  if (loading_ || commands_ == nullptr) {
    return;
  }
  const bool accepted = commands_->dispatch(
      {core::verb::apply_config_patch, core::config_patch_to_json(patch)});
  if (!accepted) {
    populate_panes(model_);
  }
}

// The session's rules, reflected: the pane never re-enforces them.
void qt_user_interface::apply_lock_state()
{
  const bool idle = session_idle_;
  const QString fixed =
      QStringLiteral("Stop the session to change this setting.");
  QWidget* const fixed_fields[] = {input_source_,
                                   input_port_,
                                   input_capture_,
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
  const QString label = QString::fromStdString(text);
  QMetaObject::invokeMethod(
      state_chip_,
      [this, label, is_failed]
      {
        state_chip_->setText(label);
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
        session_idle_ = sample.state == core::link_state::idle;
        rate_owner_ = sample.rate_owner;
        destination_from_backplane_ = sample.destination_from_backplane;
        session_id_ = sample.session_id;
        session_state_ = sample.session_state;
        psk_state_ = sample.psk_state;
        encoder_name_ = sample.encoder_name;
        const bool was_bridged = bridge_present_;
        bridge_present_ = sample.bridge_present;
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
  // The dialog that reads this roster is the next task; nothing renders it yet.
  (void)adapters;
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

void qt_user_interface::set_bridge_discovered(const std::string&,
                                              const std::string&,
                                              const std::string&,
                                              bool)
{
}

void qt_user_interface::set_bridge_token(const std::string&) {}

void qt_user_interface::set_bridge_message(const std::string&, bool) {}

void qt_user_interface::set_bridge_calibration(const std::string&, bool) {}

void qt_user_interface::set_bridge_calibrate_enabled(bool) {}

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

void qt_user_interface::set_capture_sources(
    const std::vector<std::pair<std::string, std::string>>& sources,
    const std::string&,
    bool)
{
  if (input_capture_ == nullptr) {
    return;
  }
  const std::vector<std::pair<std::string, std::string>> found = sources;
  QMetaObject::invokeMethod(
      input_capture_,
      [this, found]
      {
        const QString keep = input_capture_->currentData().toString();
        loading_ = true;
        input_capture_->clear();
        for (const auto& [address, label] : found) {
          input_capture_->addItem(QString::fromStdString(label),
                                  QString::fromStdString(address));
        }
        if (!keep.isEmpty()) {
          select_combo_data(input_capture_, input_capture_->findData(keep));
        }
        loading_ = false;
      },
      Qt::QueuedConnection);
}

void qt_user_interface::set_encoder_target(const std::string&) {}

void qt_user_interface::set_session_psk(const std::string&, int) {}

void qt_user_interface::set_wan_telemetry(int, int) {}

void qt_user_interface::set_hosted_ids(long, long) {}

void qt_user_interface::add_ndi_choices(const std::vector<std::string>&) {}

void qt_user_interface::clear_ndi_choices() {}

void qt_user_interface::set_ndi_available(bool) {}

void qt_user_interface::choose_capture_input(input_config*) {}

void qt_user_interface::refresh_capture(FuncPtr) {}

void qt_user_interface::edit_uplinks() {}

void qt_user_interface::lock() {}

void qt_user_interface::unlock() {}
