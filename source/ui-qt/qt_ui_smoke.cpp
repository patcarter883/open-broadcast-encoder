// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// Builds the window and spins the loop with no display: the only runtime proof
// this environment can give. CTest supplies QT_QPA_PLATFORM=offscreen.

#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QString>
#include <QTimer>
#include <QWidget>
#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "core/config_patch_json.h"
#include "core/status.h"
#include "ui/ui_interface.h"
#include "ui_factory.h"

namespace
{
int failures = 0;

void check(bool ok, const char* what)
{
  if (!ok) {
    std::fprintf(stderr, "qt_ui_smoke: FAIL %s\n", what);
    ++failures;
  }
}

QWidget* window()
{
  // A QComboBox puts its popup container among the top-level widgets, so the
  // main window is the one that owns the panes.
  const QWidgetList windows = QApplication::topLevelWidgets();
  for (QWidget* candidate : windows) {
    if (candidate->findChild<QWidget*>(QStringLiteral("pages")) != nullptr) {
      return candidate;
    }
  }
  return windows.isEmpty() ? nullptr : windows.first();
}

QPlainTextEdit* pane(const QString& object_name)
{
  QWidget* top = window();
  return top == nullptr ? nullptr
                        : top->findChild<QPlainTextEdit*>(object_name);
}

template<typename T>
T* control(const char* object_name)
{
  QWidget* top = window();
  return top == nullptr ? nullptr
                        : top->findChild<T*>(QString::fromUtf8(object_name));
}

std::vector<QString> tile_texts()
{
  std::vector<QString> texts;
  QWidget* top = window();
  if (top == nullptr) {
    return texts;
  }
  const QList<QLabel*> tiles =
      top->findChildren<QLabel*>(QStringLiteral("tileValue"));
  for (const QLabel* tile : tiles) {
    texts.push_back(tile->text());
  }
  return texts;
}

bool shows(const char* text)
{
  const std::vector<QString> texts = tile_texts();
  return std::find(texts.cbegin(), texts.cend(), QString::fromUtf8(text))
      != texts.cend();
}

// Main's handler in miniature: parse, accept or refuse, and re-read the model.
struct patch_sink
{
  core::config_patch model;
  int calls = 0;
  std::string last;
  bool refuse = false;
  ui_interface* ui = nullptr;

  void merge(const core::config_patch& patch)
  {
    if (patch.selected_input_mode) {
      model.selected_input_mode = patch.selected_input_mode;
    }
    if (patch.selected_input) {
      model.selected_input = patch.selected_input;
    }
    if (patch.listen_port) {
      model.listen_port = patch.listen_port;
    }
    if (patch.capture_address) {
      model.capture_address = patch.capture_address;
    }
    if (patch.capture_name) {
      model.capture_name = patch.capture_name;
    }
    if (patch.selected_codec) {
      model.selected_codec = patch.selected_codec;
    }
    if (patch.selected_encoder) {
      model.selected_encoder = patch.selected_encoder;
    }
    if (patch.bitrate_kbps) {
      model.bitrate_kbps = patch.bitrate_kbps;
    }
    if (patch.scaling_source) {
      model.scaling_source = patch.scaling_source;
    }
    if (patch.rist_address) {
      model.rist_address = patch.rist_address;
    }
  }

  auto operator()(const std::string& text) -> bool
  {
    ++calls;
    last = text;
    const std::optional<core::config_patch> patch =
        core::config_patch_from_json(text);
    if (!patch.has_value() || refuse) {
      return false;
    }
    merge(*patch);
    ui->set_config(model);
    return true;
  }
};
}  // namespace

int main()
{
  core::command_table table;
  patch_sink sink;
  table.bind(core::verb::apply_config_patch, std::ref(sink));
  int previews = 0;
  table.bind(core::verb::preview_start,
             [&previews](const std::string&)
             {
               ++previews;
               return true;
             });

  // Exactly main's call: one table, one factory.
  std::unique_ptr<ui_interface> ui = make_ui(table, [] {});
  sink.ui = ui.get();
  ui->init_ui();
  // main shows the window before the loop; without it there is no top-level
  // widget to find the panes under.
  ui->show(0, nullptr);

  // -- set_config populates both panes --------------------------------
  core::config_patch config;
  config.selected_input_mode = input_mode::mpegts;
  config.listen_port = std::string("5001");
  config.capture_address = std::string("/dev/video2");
  config.capture_name = std::string("Cam Link");
  config.selected_codec = codec::h265;
  config.selected_encoder = encoder::nvenc;
  config.bitrate_kbps = 8000;
  config.scaling_source = bitrate_source::remote_oob;
  ui->set_config(config);
  QCoreApplication::processEvents();

  auto* source = control<QComboBox>("inputSource");
  auto* port = control<QLineEdit>("inputPort");
  auto* capture = control<QComboBox>("inputCapture");
  auto* codec = control<QComboBox>("encodeCodec");
  auto* encoder = control<QComboBox>("encodeEncoder");
  auto* bitrate = control<QLineEdit>("encodeBitrate");
  auto* scaling = control<QComboBox>("encodeScaling");

  check(source != nullptr && port != nullptr && capture != nullptr
            && codec != nullptr && encoder != nullptr && bitrate != nullptr
            && scaling != nullptr,
        "the input and encode panes are missing a control");
  check(source != nullptr
            && source->currentData().toInt()
                == static_cast<int>(input_mode::mpegts),
        "the source selector did not take set_config");
  check(port != nullptr && port->text() == QStringLiteral("5001"),
        "the listen port did not take set_config");
  check(
      capture != nullptr
          && capture->currentData().toString() == QStringLiteral("/dev/video2"),
      "the capture device did not take set_config");
  check(codec != nullptr
            && codec->currentData().toInt() == static_cast<int>(codec::h265),
        "the codec did not take set_config");
  check(
      encoder != nullptr
          && encoder->currentData().toInt() == static_cast<int>(encoder::nvenc),
      "the encoder did not take set_config");
  check(bitrate != nullptr && bitrate->text() == QStringLiteral("8000"),
        "the bitrate did not take set_config");
  check(scaling != nullptr
            && scaling->currentData().toInt()
                == static_cast<int>(bitrate_source::remote_oob),
        "the scaling source did not take set_config");
  check(sink.calls == 0, "populating the panes dispatched a patch");

  // -- one edit, one patch, one field ---------------------------------
  sink.calls = 0;
  sink.last.clear();
  codec->setCurrentIndex(codec->findData(static_cast<int>(codec::av1)));
  const std::optional<core::config_patch> sent =
      core::config_patch_from_json(sink.last);
  check(sink.calls == 1, "the codec edit did not dispatch exactly one patch");
  check(sent.has_value() && core::config_patch_field_count(*sent) == 1
            && sent->selected_codec.has_value()
            && *sent->selected_codec == codec::av1,
        "the codec patch carried more than its one field");
  check(codec->currentData().toInt() == static_cast<int>(codec::av1),
        "the accepted codec did not stay");

  // -- a refusal puts the widget back ---------------------------------
  sink.refuse = true;
  sink.calls = 0;
  codec->setCurrentIndex(codec->findData(static_cast<int>(codec::h264)));
  check(sink.calls == 1, "the refused edit did not dispatch");
  check(codec->currentData().toInt() == static_cast<int>(codec::av1),
        "a refused codec did not revert to the model");
  // An unknown field is what main's parser refuses outright.
  check(!table.dispatch(
            {core::verb::apply_config_patch, R"({"no_such_field":1})"}),
        "an unknown field was accepted");
  sink.refuse = false;

  // -- the status document decides what is locked ---------------------
  core::status_snapshot streaming;
  streaming.bandwidth_kbps = 5920;
  streaming.quality_pct = 98;
  streaming.rtt_ms = 84;
  streaming.packets = 41231;
  streaming.packets_sum = 41231;
  streaming.retransmit_pct = 0.03;
  streaming.retransmitted_sum = 3;
  streaming.peers.push_back(
      {"10.0.0.2:5000", "wan-1", 5, 5000, 98, 84, 0.03, 41231, 3});
  streaming.state = core::link_state::streaming;
  streaming.rate_owner = "remote_oob";
  ui->set_status(streaming);
  QCoreApplication::processEvents();

  check(!source->isEnabled() && !codec->isEnabled() && !scaling->isEnabled()
            && !port->isEnabled(),
        "a fixed field stayed enabled while streaming");
  check(!source->toolTip().isEmpty(), "a disabled control did not say why");
  check(!bitrate->isEnabled(),
        "the bitrate stayed enabled under a remote rate owner");

  streaming.rate_owner = "local";
  ui->set_status(streaming);
  QCoreApplication::processEvents();
  check(bitrate->isEnabled(), "a local rate owner did not free the bitrate");
  check(!codec->isEnabled(), "the codec was freed while streaming");

  core::status_snapshot idle = streaming;
  idle.state = core::link_state::idle;
  ui->set_status(idle);
  QCoreApplication::processEvents();
  check(codec->isEnabled() && port->isEnabled(),
        "the fixed fields did not come back when idle");
  check(codec->toolTip().isEmpty(),
        "an enabled control still carried a reason");

  // -- the rest of the window, as before ------------------------------
  ui->set_encode_state("Streaming", false);
  ui->set_status(streaming);
  ui->transport_log_append("transport line one");
  ui->encode_log_append("encode line two");

  int posts = 0;
  ui->post([&posts] { ++posts; });

  QTimer::singleShot(200, [] { QCoreApplication::quit(); });
  const int result = ui->run_ui();

  check(window() != nullptr, "no top-level window after the spin");

  QPlainTextEdit* transport = pane(QStringLiteral("transportLog"));
  check(transport != nullptr
            && transport->toPlainText().contains("transport line one"),
        "transport log is missing its line");

  QPlainTextEdit* encode = pane(QStringLiteral("encodeLog"));
  check(encode != nullptr && encode->toPlainText().contains("encode line two"),
        "encode log is missing its line");

  check(posts == 1, "the posted task did not run exactly once");

  check(shows("5.92 Mbps"), "the bandwidth tile did not take the snapshot");
  check(shows("98 %"), "the quality tile did not take the snapshot");
  check(shows("84 ms"), "the rtt tile did not take the snapshot");
  check(shows("41231"), "the packets tile did not take the snapshot");
  check(shows("3"), "the retransmit tile did not take the snapshot");
  check(previews == 0, "the preview button fired without a click");

  std::printf("qt_ui_smoke: %s (%d posted, %d patched, loop exit %d)\n",
              failures == 0 ? "all assertions passed" : "failed",
              posts,
              sink.calls,
              result);
  return failures == 0 && result == 0 ? 0 : 1;
}
