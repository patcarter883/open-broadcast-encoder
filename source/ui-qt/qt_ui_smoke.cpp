// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// Builds the window and spins the loop with no display: the only runtime proof
// this environment can give. CTest supplies QT_QPA_PLATFORM=offscreen.

#include <QApplication>
#include <QCoreApplication>
#include <QLabel>
#include <QPlainTextEdit>
#include <QString>
#include <QTimer>
#include <QWidget>
#include <algorithm>
#include <cstdio>
#include <vector>

#include "core/status.h"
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

std::vector<QString> tile_texts()
{
  std::vector<QString> texts;
  const QWidgetList windows = QApplication::topLevelWidgets();
  if (windows.isEmpty()) {
    return texts;
  }
  const QList<QLabel*> tiles =
      windows.first()->findChildren<QLabel*>(QStringLiteral("tileValue"));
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
}  // namespace

int main()
{
  qt_user_interface ui([] {});
  ui.init_ui();

  ui.set_encode_state("Streaming", false);
  core::status_snapshot status;
  status.bandwidth_kbps = 5920;
  status.quality_pct = 98;
  status.rtt_ms = 84;
  status.packets = 41231;
  status.packets_sum = 41231;
  status.retransmit_pct = 0.03;
  status.retransmitted_sum = 3;
  status.peers.push_back(
      {"10.0.0.2:5000", "wan-1", 5, 5000, 98, 84, 0.03, 41231, 3});
  ui.set_status(status);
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

  check(shows("5.92 Mbps"), "the bandwidth tile did not take the snapshot");
  check(shows("98 %"), "the quality tile did not take the snapshot");
  check(shows("84 ms"), "the rtt tile did not take the snapshot");
  check(shows("41231"), "the packets tile did not take the snapshot");
  check(shows("3"), "the retransmit tile did not take the snapshot");

  std::printf("qt_ui_smoke: %s (%d posted, loop exit %d)\n",
              failures == 0 ? "all assertions passed" : "failed",
              posts,
              result);
  return failures == 0 && result == 0 ? 0 : 1;
}
