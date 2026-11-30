// Qt lane probe — not product code.
//
// Purpose: answer "does Qt 6 Widgets build, run and deploy on the Windows (MSYS2/MinGW) lane, and what
// does the payload weigh?" on a CI runner we can read, before the encoder's UI migration depends on it.
//
// It deliberately exercises the three things the migration needs, not just a label:
//   * a table and a log pane (the two widgets the console is made of)
//   * a plain std::thread updating widgets with no mutex and no event-loop wake call
//   * headless rendering (QT_QPA_PLATFORM=offscreen) so the gate needs no display
//
// Exits 0 and prints one machine-readable line, so the workflow can report versions and sizes.

#include <QApplication>
#include <QGuiApplication>
#include <QHeaderView>
#include <QLabel>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

int main(int argc, char** argv) {
  QApplication app(argc, argv);

  QMainWindow win;
  win.setWindowTitle("qt-lane-probe");
  win.resize(720, 420);

  auto* root = new QWidget;
  auto* lay = new QVBoxLayout(root);
  auto* title = new QLabel(QString("Qt %1 on %2").arg(qVersion(), QSysInfo::productType()));
  lay->addWidget(title);

  auto* table = new QTableWidget(2, 3);
  table->setHorizontalHeaderLabels({"PEER", "MBPS", "QUALITY"});
  table->verticalHeader()->setVisible(false);
  table->horizontalHeader()->setStretchLastSection(true);
  const char* rows[2][3] = {{"10.9.0.14", "3.01", "99%"}, {"10.9.0.42", "2.91", "97%"}};
  for (int r = 0; r < 2; ++r)
    for (int c = 0; c < 3; ++c) table->setItem(r, c, new QTableWidgetItem(rows[r][c]));
  lay->addWidget(table, 1);

  auto* log = new QPlainTextEdit;
  log->setReadOnly(true);
  log->setMaximumBlockCount(200);
  lay->addWidget(log, 1);

  win.setCentralWidget(root);
  win.show();

  // No mutex, no wake call: a queued invocation is the whole mechanism.
  std::atomic<bool> done{false};
  std::thread worker([&log, &done] {
    for (int i = 0; i < 3; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      const QString line = QString("worker tick %1").arg(i + 1);
      QMetaObject::invokeMethod(log, [log, line] { log->appendPlainText(line); },
                                Qt::QueuedConnection);
    }
    done.store(true);
  });

  const QString shot = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString();
  int rc = 0;
  QTimer::singleShot(1200, [&] {
    if (!shot.isEmpty() && !win.grab().save(shot)) {
      std::printf("probe: WARNING could not write %s\n", shot.toLocal8Bit().constData());
    }
    app.quit();
  });
  rc = app.exec();
  worker.join();

  std::printf("probe: qt=%s platform=%s log_lines=%d exit=%d\n", qVersion(),
              QGuiApplication::platformName().toLocal8Bit().constData(), log->blockCount(), rc);
  return rc;
}
