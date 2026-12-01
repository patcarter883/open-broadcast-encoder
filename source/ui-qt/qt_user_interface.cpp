// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <QAbstractItemView>
#include <QApplication>
#include <QButtonGroup>
#include <QFile>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMainWindow>
#include <QMetaObject>
#include <QPlainTextEdit>
#include <QStatusBar>
#include <QStyle>
#include <QTabBar>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextCursor>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>
#include <utility>

#include "ui-qt/qt_user_interface.h"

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

qt_user_interface::qt_user_interface(std::function<void()> measure_all)
    : measure_all_(std::move(measure_all))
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

  auto* tiles = new QWidget(content);
  tiles->setObjectName(QStringLiteral("tiles"));
  auto* tile_row = new QHBoxLayout(tiles);
  tile_row->setContentsMargins(0, 0, 0, 0);
  tile_row->setSpacing(10);
  tile_bandwidth_ = add_tile(tile_row, "Sending");
  tile_quality_ = add_tile(tile_row, "Link quality");
  tile_rtt_ = add_tile(tile_row, "RTT");
  tile_packets_ = add_tile(tile_row, "Packets");
  tile_retransmit_ = add_tile(tile_row, "Retransmit");
  body->addWidget(tiles);

  peers_ = new QTableWidget(0, 1, content);
  peers_->setObjectName(QStringLiteral("peers"));
  peers_->horizontalHeader()->setVisible(false);
  peers_->verticalHeader()->setVisible(false);
  peers_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  peers_->setSelectionMode(QAbstractItemView::NoSelection);
  peers_->setFocusPolicy(Qt::NoFocus);
  peers_->setShowGrid(false);
  body->addWidget(peers_, 1);

  auto* log_strip = new QWidget(content);
  log_strip->setObjectName(QStringLiteral("logStrip"));
  log_strip->setMinimumHeight(150);
  auto* log_row = new QHBoxLayout(log_strip);
  log_row->setContentsMargins(0, 0, 0, 0);
  log_row->setSpacing(10);
  transport_log_ = add_log(log_row, "Transport", "transportLog");
  encode_log_ = add_log(log_row, "Encode", "encodeLog");
  body->addWidget(log_strip, 2);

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

void qt_user_interface::set_input_status(const std::string&) {}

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

void qt_user_interface::set_hosted_state(const std::string&, bool) {}

void qt_user_interface::set_hosted_token(const std::string&) {}

void qt_user_interface::set_hosted_session_held(bool) {}

void qt_user_interface::set_stream_stopped() {}

void qt_user_interface::set_capture_sources(
    const std::vector<std::pair<std::string, std::string>>&,
    const std::string&,
    bool)
{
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
