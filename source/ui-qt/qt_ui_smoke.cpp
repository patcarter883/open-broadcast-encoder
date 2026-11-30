// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// Builds the window and spins the loop with no display: the only runtime proof
// this environment can give. CTest supplies QT_QPA_PLATFORM=offscreen.

#include <QApplication>
#include <QCoreApplication>
#include <QPlainTextEdit>
#include <QString>
#include <QTimer>
#include <QWidget>
#include <cstdio>

#include "ui-qt/qt_user_interface.h"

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

QPlainTextEdit* pane(const QString& object_name)
{
  const QWidgetList windows = QApplication::topLevelWidgets();
  if (windows.isEmpty()) {
    return nullptr;
  }
  return windows.first()->findChild<QPlainTextEdit*>(object_name);
}
}  // namespace

int main()
{
  qt_user_interface ui([] {});
  ui.init_ui();

  ui.set_encode_state("Streaming", false);
  link_stats_view sample;
  sample.bandwidth_kbps = 5920;
  sample.quality_pct = 98;
  sample.rtt_ms = 84;
  sample.total_packets = 41231;
  sample.retransmitted = 12;
  sample.encode_kbps = 6000;
  ui.set_link_stats(sample);
  ui.set_link_peers({"leg 0 · wlan0 · 84 ms", "leg 1 · eth0 · 91 ms"});
  ui.transport_log_append("transport line one");
  ui.encode_log_append("encode line two");

  int posts = 0;
  ui.post([&posts] { ++posts; });

  QTimer::singleShot(200, [] { QCoreApplication::quit(); });
  const int result = ui.run_ui();

  check(!QApplication::topLevelWidgets().isEmpty(),
        "no top-level window after the spin");

  QPlainTextEdit* transport = pane(QStringLiteral("transportLog"));
  check(transport != nullptr
            && transport->toPlainText().contains("transport line one"),
        "transport log is missing its line");

  QPlainTextEdit* encode = pane(QStringLiteral("encodeLog"));
  check(encode != nullptr && encode->toPlainText().contains("encode line two"),
        "encode log is missing its line");

  check(posts == 1, "the posted task did not run exactly once");

  std::printf("qt_ui_smoke: %s (%d posted, loop exit %d)\n",
              failures == 0 ? "4 assertions passed" : "failed",
              posts,
              result);
  return failures == 0 && result == 0 ? 0 : 1;
}
