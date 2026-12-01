// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// Builds the window and spins the loop with no display: the only runtime proof
// this environment can give. CTest supplies QT_QPA_PLATFORM=offscreen.

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QEvent>
#include <QFontMetrics>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QString>
#include <QTableWidget>
#include <QTimer>
#include <QWidget>
#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "core/config_patch_json.h"
#include "core/status.h"
#include "ui-qt/qt_user_interface.h"
#include "ui-qt/ui_interface.h"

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

// Every string any widget can render, announce or explain: one place to scan.
std::vector<QString> widget_strings()
{
  std::vector<QString> out;
  for (const QWidget* widget : QApplication::allWidgets()) {
    out.push_back(widget->toolTip());
    out.push_back(widget->statusTip());
    out.push_back(widget->whatsThis());
    out.push_back(widget->accessibleName());
    out.push_back(widget->accessibleDescription());
    out.push_back(widget->windowTitle());
    if (const auto* label = qobject_cast<const QLabel*>(widget)) {
      out.push_back(label->text());
    }
    if (const auto* edit = qobject_cast<const QLineEdit*>(widget)) {
      out.push_back(edit->text());
      out.push_back(edit->placeholderText());
    }
    if (const auto* button = qobject_cast<const QAbstractButton*>(widget)) {
      out.push_back(button->text());
    }
    if (const auto* log = qobject_cast<const QPlainTextEdit*>(widget)) {
      out.push_back(log->toPlainText());
      out.push_back(log->placeholderText());
    }
    if (const auto* combo = qobject_cast<const QComboBox*>(widget)) {
      out.push_back(combo->currentText());
      for (int i = 0; i < combo->count(); ++i) {
        out.push_back(combo->itemText(i));
      }
    }
    if (const auto* table = qobject_cast<const QTableWidget*>(widget)) {
      for (int row = 0; row < table->rowCount(); ++row) {
        for (int column = 0; column < table->columnCount(); ++column) {
          if (const QTableWidgetItem* item = table->item(row, column)) {
            out.push_back(item->text());
          }
        }
      }
    }
  }
  return out;
}

// How many widget strings carry `needle`, printing the first offender.
int widget_mentions(const QString& needle)
{
  int hits = 0;
  for (const QString& text : widget_strings()) {
    if (text.contains(needle)) {
      ++hits;
      if (hits == 1) {
        std::fprintf(stderr,
                     "qt_ui_smoke: a widget carries the supplied secret: %s\n",
                     text.toUtf8().constData());
      }
    }
  }
  return hits;
}

QList<QLineEdit*> bond_weights()
{
  QWidget* top = window();
  return top == nullptr
      ? QList<QLineEdit*> {}
      : top->findChildren<QLineEdit*>(QStringLiteral("bondWeight"));
}

QLineEdit* bond_weight(const char* leg)
{
  for (QLineEdit* edit : bond_weights()) {
    if (edit->property("leg").toString() == QString::fromUtf8(leg)) {
      return edit;
    }
  }
  return nullptr;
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
    if (patch.backplane_url) {
      model.backplane_url = patch.backplane_url;
    }
    if (patch.encoder_name) {
      model.encoder_name = patch.encoder_name;
    }
    if (patch.mpegts_alignment) {
      model.mpegts_alignment = patch.mpegts_alignment;
    }
    if (patch.uplinks) {
      if (!model.uplinks) {
        model.uplinks.emplace();
      }
      for (const core::leg_weight& leg : *patch.uplinks) {
        bool found = false;
        for (auto it = model.uplinks->begin(); it != model.uplinks->end();) {
          if (it->name != leg.name) {
            ++it;
            continue;
          }
          found = true;
          if (leg.fixed_weight.has_value()) {
            it->fixed_weight = leg.fixed_weight;
            ++it;
          } else {
            it = model.uplinks->erase(it);  // a name alone removes the leg
          }
        }
        if (!found && leg.fixed_weight.has_value()) {
          model.uplinks->push_back(leg);
        }
      }
    }
    if (patch.encrypt_wan_leg) {
      model.encrypt_wan_leg = patch.encrypt_wan_leg;
    }
    if (patch.bridge_address) {
      model.bridge_address = patch.bridge_address;
    }
    if (patch.bridge_listen_url) {
      model.bridge_listen_url = patch.bridge_listen_url;
    }
    if (patch.bridge_forward_to) {
      model.bridge_forward_to = patch.bridge_forward_to;
    }
    if (patch.bridge_interface) {
      model.bridge_interface = patch.bridge_interface;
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
  int sign_ins = 0;
  int sign_outs = 0;
  int allocates = 0;
  int end_sessions = 0;
  table.bind(core::verb::hosted_sign_in,
             [&sign_ins](const std::string&)
             {
               ++sign_ins;
               return true;
             });
  table.bind(core::verb::hosted_sign_out,
             [&sign_outs](const std::string&)
             {
               ++sign_outs;
               return true;
             });
  table.bind(core::verb::hosted_allocate,
             [&allocates](const std::string&)
             {
               ++allocates;
               return true;
             });
  table.bind(core::verb::hosted_end_session,
             [&end_sessions](const std::string&)
             {
               ++end_sessions;
               return true;
             });
  int bridge_finds = 0;
  int bridge_claims = 0;
  int bridge_applies = 0;
  int bridge_calibrates = 0;
  table.bind(core::verb::bridge_find,
             [&bridge_finds](const std::string&)
             {
               ++bridge_finds;
               return true;
             });
  table.bind(core::verb::bridge_claim,
             [&bridge_claims](const std::string&)
             {
               ++bridge_claims;
               return true;
             });
  table.bind(core::verb::bridge_apply,
             [&bridge_applies](const std::string&)
             {
               ++bridge_applies;
               return true;
             });
  table.bind(core::verb::bridge_calibrate,
             [&bridge_calibrates](const std::string&)
             {
               ++bridge_calibrates;
               return true;
             });
  // The session's own two verbs: counted, and refusable on demand.
  int starts = 0;
  int stops = 0;
  bool refuse_start = false;
  table.bind(core::verb::start,
             [&starts, &refuse_start](const std::string&)
             {
               ++starts;
               return !refuse_start;
             });
  table.bind(core::verb::stop,
             [&stops](const std::string&)
             {
               ++stops;
               return true;
             });

  // Exactly main's call: one table, and the callback as supplied.
  int measures = 0;
  std::unique_ptr<ui_interface> ui =
      std::make_unique<qt_user_interface>(&table, [&measures] { ++measures; });
  sink.ui = ui.get();
  ui->init_ui();
  // main shows the window before the loop; without it there is no top-level
  // widget to find the panes under.
  ui->show(0, nullptr);

  // -- set_config populates both panes --------------------------------
  core::config_patch config;
  config.selected_input_mode = input_mode::mpegts;
  config.listen_port = std::string("5001");
  config.selected_codec = codec::h265;
  config.selected_encoder = encoder::nvenc;
  config.bitrate_kbps = 8000;
  config.scaling_source = bitrate_source::remote_oob;
  config.rist_address = std::string("rist://10.9.0.14:5000");
  config.backplane_url = std::string("https://backplane.test");
  config.encoder_name = std::string("enc-01");
  config.mpegts_alignment = 3;
  config.encrypt_wan_leg = true;
  config.bridge_address = std::string("10.9.0.2");
  config.bridge_listen_url = std::string("rist://0.0.0.0:6000");
  config.bridge_forward_to = std::string("rist://10.9.0.1:6000");
  config.bridge_interface = std::string("eth1");
  config.uplinks.emplace();
  config.uplinks->push_back({"wan-1", 120});
  config.uplinks->push_back({"wan-2", 80});
  ui->set_config(config);
  // The sink is main: its model is what a later patch is merged into.
  sink.model = config;
  QCoreApplication::processEvents();

  auto* source = control<QComboBox>("inputSource");
  auto* port = control<QLineEdit>("inputPort");
  auto* codec = control<QComboBox>("encodeCodec");
  auto* encoder = control<QComboBox>("encodeEncoder");
  auto* bitrate = control<QLineEdit>("encodeBitrate");
  auto* scaling = control<QComboBox>("encodeScaling");

  check(source != nullptr && port != nullptr && codec != nullptr
            && encoder != nullptr && bitrate != nullptr && scaling != nullptr,
        "the input and encode panes are missing a control");
  check(source != nullptr
            && source->currentData().toInt()
                == static_cast<int>(input_mode::mpegts),
        "the source selector did not take set_config");
  check(port != nullptr && port->text() == QStringLiteral("5001"),
        "the listen port did not take set_config");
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

  // -- the header's actions follow the state document, never the click --
  auto* action_start = control<QPushButton>("actionStart");
  auto* action_stop = control<QPushButton>("actionStop");
  auto* operator_line = control<QLabel>("statusMessage");
  check(action_start != nullptr && action_stop != nullptr
            && operator_line != nullptr,
        "the header has no Start and Stop control");

  auto set_state = [&](core::link_state state)
  {
    core::status_snapshot sample = idle;
    sample.state = state;
    ui->set_status(sample);
    QCoreApplication::processEvents();
  };

  // Ten assertions: five states, both buttons each.
  struct matrix_row
  {
    core::link_state state;
    bool start;
    bool stop;
    const char* name;
  };
  const matrix_row matrix[] = {
      {core::link_state::idle, true, false, "idle"},
      {core::link_state::starting, false, true, "starting"},
      {core::link_state::streaming, false, true, "streaming"},
      {core::link_state::stopping, false, false, "stopping"},
      {core::link_state::failed, true, false, "failed"},
  };
  for (const matrix_row& entry : matrix) {
    set_state(entry.state);
    const std::string name(entry.name);
    const std::string start_what = "Start is wrong in " + name;
    const std::string stop_what = "Stop is wrong in " + name;
    check(action_start != nullptr && action_start->isEnabled() == entry.start,
          start_what.c_str());
    check(action_stop != nullptr && action_stop->isEnabled() == entry.stop,
          stop_what.c_str());
    // A disabled control says why; an enabled one has no excuse to give.
    const std::string start_why = "no reason on a disabled Start in " + name;
    const std::string stop_why = "no reason on a disabled Stop in " + name;
    check(action_start != nullptr
              && (entry.start || !action_start->toolTip().isEmpty()),
          start_why.c_str());
    check(action_stop != nullptr
              && (entry.stop || !action_stop->toolTip().isEmpty()),
          stop_why.c_str());
  }
  set_state(core::link_state::starting);
  check(action_stop != nullptr
            && action_stop->toolTip() == QStringLiteral("Cancel the start."),
        "a start in flight cannot be abandoned");

  // The stop deadline is not a live stream: neither button offers anything.
  set_state(core::link_state::stopping);
  check(action_start != nullptr && action_stop != nullptr
            && !action_start->isEnabled() && !action_stop->isEnabled()
            && action_start->toolTip() == QStringLiteral("Stopping…")
            && action_stop->toolTip() == QStringLiteral("Stopping…"),
        "a stop in flight still offered a second action");

  // -- one click, one dispatch, and the state still decides -----------
  set_state(core::link_state::idle);
  starts = 0;
  stops = 0;
  const int patched_before = sink.calls;
  if (action_start != nullptr) {
    action_start->click();
  }
  QCoreApplication::processEvents();
  check(starts == 1 && stops == 0,
        "one Start click did not dispatch start exactly once");
  check(sink.calls == patched_before, "Start also travelled as a patch");
  check(action_start != nullptr && action_start->isEnabled()
            && action_stop != nullptr && !action_stop->isEnabled(),
        "a Start click moved the buttons off the state");

  set_state(core::link_state::streaming);
  starts = 0;
  stops = 0;
  if (action_stop != nullptr) {
    action_stop->click();
  }
  QCoreApplication::processEvents();
  check(stops == 1 && starts == 0,
        "one Stop click did not dispatch stop exactly once");
  check(action_stop != nullptr && action_stop->isEnabled()
            && action_start != nullptr && !action_start->isEnabled(),
        "a Stop click moved the buttons off the state");

  // -- a refused start says why and leaves the buttons alone ----------
  set_state(core::link_state::idle);
  starts = 0;
  refuse_start = true;
  if (operator_line != nullptr) {
    operator_line->setText(QStringLiteral("Ready"));
  }
  if (action_start != nullptr) {
    action_start->click();
  }
  QCoreApplication::processEvents();
  check(starts == 1, "a refused start was not attempted");
  check(operator_line != nullptr && !operator_line->text().isEmpty()
            && operator_line->text().contains(QStringLiteral("refused")),
        "a refused start wrote no reason into the operator line");
  check(action_start != nullptr && action_start->isEnabled()
            && action_start->toolTip().isEmpty() && action_stop != nullptr
            && !action_stop->isEnabled()
            && action_stop->toolTip() == QStringLiteral("Nothing is running."),
        "a refused start moved the buttons off the state");
  refuse_start = false;

  // -- the empty peers hint fits its column ---------------------------
  core::status_snapshot no_legs = idle;
  no_legs.peers.clear();
  ui->set_status(no_legs);
  QCoreApplication::processEvents();
  auto* peers = control<QTableWidget>("peers");
  const QTableWidgetItem* hint = peers == nullptr ? nullptr : peers->item(0, 0);
  check(hint != nullptr
            && hint->text() == QStringLiteral("No legs reported yet."),
        "the empty peers row does not say so");
  check(peers != nullptr && hint != nullptr
            && peers->horizontalHeader()->sectionResizeMode(0)
                == QHeaderView::Stretch,
        "the peers column does not fill its table");
  // The item's own sizeHint() is (-1,-1) until a delegate measures it.
  check(peers != nullptr && hint != nullptr
            && peers->columnWidth(0)
                >= QFontMetrics(peers->font()).horizontalAdvance(hint->text()),
        "the peers column elides its hint");
  set_state(core::link_state::idle);

  // -- the destination pane derives its chips from the status document --
  auto* destination = control<QLineEdit>("destinationAddress");
  auto* destination_chip = control<QLabel>("destinationChip");
  auto* rate_chip = control<QLabel>("rateChip");
  auto* psk_chip = control<QLabel>("pskChip");
  auto* session_line = control<QLabel>("sessionLine");
  auto* bridge_chip = control<QLabel>("bridgeChip");
  auto* alignment = control<QLineEdit>("advancedAlignment");
  auto* bond_note = control<QLabel>("bondNote");

  check(destination != nullptr && destination_chip != nullptr
            && rate_chip != nullptr && psk_chip != nullptr
            && session_line != nullptr && bridge_chip != nullptr
            && alignment != nullptr && bond_note != nullptr,
        "the destination pane is missing a control");
  check(destination != nullptr
            && destination->text() == QStringLiteral("rist://10.9.0.14:5000"),
        "the destination did not take set_config");
  check(alignment != nullptr && alignment->text() == QStringLiteral("3"),
        "the alignment did not take set_config");
  check(destination_chip != nullptr && destination_chip->isHidden()
            && destination_chip->text().isEmpty(),
        "a local destination carried the backplane chip");
  check(bond_weights().size() == 2,
        "the bond rows did not follow the configured legs");

  core::status_snapshot backplane = idle;
  backplane.destination_from_backplane = true;
  backplane.destination = "rist://203.0.113.9:6000";
  backplane.session_id = "sess-42";
  backplane.session_state = "allocated";
  backplane.encoder_name = "enc-01";
  backplane.psk_state = "set";
  backplane.rate_owner = "remote_oob";
  ui->set_status(backplane);
  QCoreApplication::processEvents();
  check(destination != nullptr && destination->isReadOnly(),
        "a backplane destination stayed editable");
  check(
      destination_chip != nullptr && !destination_chip->isHidden()
          && destination_chip->text() == QStringLiteral("set by the backplane"),
      "the backplane chip did not say who chose the destination");
  check(rate_chip != nullptr
            && rate_chip->text() == QStringLiteral("rate: receiver"),
        "the rate chip did not follow rate_owner");
  check(psk_chip != nullptr && psk_chip->text() == QStringLiteral("key set"),
        "the psk chip did not follow psk_state");
  check(
      session_line != nullptr
          && session_line->text() == QStringLiteral("allocated \u00b7 enc-01"),
      "the session line did not carry the state and the encoder name");
  // The key itself never reaches the pane: this call has nowhere to put it.
  ui->set_session_psk("s3cret-psk-value", 128);
  QCoreApplication::processEvents();
  check(psk_chip->text() == QStringLiteral("key set")
            || psk_chip->text() == QStringLiteral("no key"),
        "the psk chip rendered something other than its two strings");

  backplane.destination_from_backplane = false;
  backplane.psk_state = "not set";
  ui->set_status(backplane);
  QCoreApplication::processEvents();
  check(destination != nullptr && !destination->isReadOnly(),
        "a local destination stayed read-only");
  check(destination_chip != nullptr && destination_chip->isHidden(),
        "the backplane chip outlived the backplane destination");
  check(psk_chip != nullptr && psk_chip->text() == QStringLiteral("no key"),
        "the psk chip did not follow a cleared key");

  // -- one address edit, one patch; a refusal reverts ------------------
  sink.calls = 0;
  sink.last.clear();
  destination->setText(QStringLiteral("rist://198.51.100.7:5001"));
  destination->editingFinished();
  const std::optional<core::config_patch> address =
      core::config_patch_from_json(sink.last);
  check(sink.calls == 1, "the address edit did not dispatch exactly one patch");
  check(address.has_value() && core::config_patch_field_count(*address) == 1
            && address->rist_address.has_value()
            && *address->rist_address == "rist://198.51.100.7:5001",
        "the address patch carried more than its one field");

  sink.refuse = true;
  sink.calls = 0;
  destination->setText(QStringLiteral("rist://192.0.2.44:5002"));
  destination->editingFinished();
  check(sink.calls == 1, "the refused address edit did not dispatch");
  check(destination->text() == QStringLiteral("rist://198.51.100.7:5001"),
        "a refused address did not revert to the model");
  sink.refuse = false;

  // -- Destination ▸ Session: fields, four verbs, and no token ---------
  auto* backplane_edit = control<QLineEdit>("backplaneUrl");
  auto* session_name = control<QLineEdit>("sessionEncoderName");
  auto* token_label = control<QLabel>("deviceToken");
  auto* hosted_state = control<QLabel>("hostedState");
  auto* sign_in = control<QPushButton>("hostedSignIn");
  auto* sign_out = control<QPushButton>("hostedSignOut");
  auto* allocate = control<QPushButton>("hostedAllocate");
  auto* end_session = control<QPushButton>("hostedEndSession");

  check(backplane_edit != nullptr && session_name != nullptr
            && token_label != nullptr && hosted_state != nullptr
            && sign_in != nullptr && sign_out != nullptr && allocate != nullptr
            && end_session != nullptr,
        "the session panel is missing a control");
  check(
      backplane_edit != nullptr
          && backplane_edit->text() == QStringLiteral("https://backplane.test"),
      "the backplane URL did not take set_config");
  check(session_name != nullptr
            && session_name->text() == QStringLiteral("enc-01"),
        "the encoder name did not take set_config");
  check(token_label != nullptr
            && token_label->text() == QStringLiteral("no token"),
        "the token label did not start at no token");
  check(
      hosted_state != nullptr
          && hosted_state->text() == QStringLiteral("allocated \u00b7 sess-42"),
      "the state line did not carry the session state and id");

  check(sign_in->isEnabled() && !sign_out->isEnabled() && !allocate->isEnabled()
            && !end_session->isEnabled(),
        "the hosted actions did not follow the signed-out, session-free state");
  check(!end_session->toolTip().isEmpty(),
        "a disabled hosted action did not say why");

  // -- Sign in goes down on dispatch, up on the next state -------------
  sign_in->click();
  QCoreApplication::processEvents();
  check(sign_ins == 1, "Sign in did not dispatch its verb");
  check(!sign_in->isEnabled(),
        "Sign in stayed enabled while a sign-in was in flight");
  ui->set_hosted_state("Signed in.", false);
  QCoreApplication::processEvents();
  check(sign_in->isEnabled(),
        "Sign in did not come back when the next state arrived");

  // -- the supplied token reaches no widget ----------------------------
  const QString token = QStringLiteral("tok-5f4c9d2a7e");
  ui->set_hosted_token(token.toStdString());
  QCoreApplication::processEvents();
  check(token_label->text() == QStringLiteral("device token set"),
        "the token label did not follow set_hosted_token");
  check(!sign_in->isEnabled() && sign_out->isEnabled() && allocate->isEnabled(),
        "the hosted actions did not follow a sign-in");
  check(widget_mentions(token) == 0,
        "the supplied device token reached a widget");

  // -- End Session asks, and a cancel sends nothing --------------------
  ui->set_hosted_session_held(true);
  QCoreApplication::processEvents();
  check(end_session->isEnabled() && !sign_in->isEnabled()
            && !sign_out->isEnabled() && !allocate->isEnabled(),
        "a held session did not leave End Session as the one live action");

  end_session->click();
  QCoreApplication::processEvents();
  auto* box = window() == nullptr
      ? nullptr
      : window()->findChild<QMessageBox*>(QStringLiteral("endSessionConfirm"));
  check(box != nullptr, "End Session did not ask for confirmation");
  check(box != nullptr && box->text().contains(QStringLiteral("sess-42")),
        "the confirmation did not name the session id");
  auto* cancel = box == nullptr
      ? nullptr
      : box->findChild<QPushButton*>(QStringLiteral("endSessionConfirmCancel"));
  check(cancel != nullptr, "the confirmation has no Cancel");
  if (cancel != nullptr) {
    cancel->click();
  }
  QCoreApplication::processEvents();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  check(end_sessions == 0, "a cancelled End Session dispatched anyway");
  check(window() == nullptr
            || window()->findChild<QMessageBox*>(
                   QStringLiteral("endSessionConfirm"))
                == nullptr,
        "the confirmation outlived its Cancel");
  check(end_session->isEnabled(), "End Session did not come back after Cancel");

  // -- End Session asks, and an accept sends it exactly once -----------
  end_session->click();
  QCoreApplication::processEvents();
  auto* second = window() == nullptr
      ? nullptr
      : window()->findChild<QMessageBox*>(QStringLiteral("endSessionConfirm"));
  check(second != nullptr, "End Session did not ask the second time");
  auto* accept = second == nullptr
      ? nullptr
      : second->findChild<QPushButton*>(
          QStringLiteral("endSessionConfirmAccept"));
  check(accept != nullptr, "the confirmation has no End Session button");
  if (accept != nullptr) {
    accept->click();
  }
  QCoreApplication::processEvents();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  QCoreApplication::processEvents();
  check(end_sessions == 1,
        "an accepted End Session did not dispatch its verb exactly once");
  check(widget_mentions(token) == 0,
        "the supplied device token reached a widget after the session actions");

  ui->set_hosted_state("Session ended", false);
  ui->set_hosted_session_held(false);
  QCoreApplication::processEvents();
  check(!end_session->isEnabled(),
        "End Session stayed live with no session held");

  // -- one backplane URL edit, one patch; a refusal reverts ------------
  sink.calls = 0;
  sink.last.clear();
  backplane_edit->setText(QStringLiteral("https://backplane.next"));
  backplane_edit->editingFinished();
  const std::optional<core::config_patch> backplane_patch =
      core::config_patch_from_json(sink.last);
  check(sink.calls == 1,
        "the backplane URL edit did not dispatch exactly one patch");
  check(backplane_patch.has_value()
            && core::config_patch_field_count(*backplane_patch) == 1
            && backplane_patch->backplane_url.has_value()
            && *backplane_patch->backplane_url == "https://backplane.next",
        "the backplane URL patch carried more than its one field");

  sink.refuse = true;
  sink.calls = 0;
  backplane_edit->setText(QStringLiteral("https://refused.example"));
  backplane_edit->editingFinished();
  check(sink.calls == 1, "the refused backplane URL edit did not dispatch");
  check(backplane_edit->text() == QStringLiteral("https://backplane.next"),
        "a refused backplane URL did not revert to the model");
  sink.refuse = false;

  // -- one encoder name edit, one patch --------------------------------
  sink.calls = 0;
  sink.last.clear();
  session_name->setText(QStringLiteral("enc-02"));
  session_name->editingFinished();
  const std::optional<core::config_patch> name_patch =
      core::config_patch_from_json(sink.last);
  check(sink.calls == 1,
        "the encoder name edit did not dispatch exactly one patch");
  check(name_patch.has_value()
            && core::config_patch_field_count(*name_patch) == 1
            && name_patch->encoder_name.has_value()
            && *name_patch->encoder_name == "enc-02",
        "the encoder name patch carried more than its one field");

  // -- Destination ▸ Bridge: the address, the actions, the token -------
  auto* bridge_address_edit = control<QLineEdit>("bridgeAddress");
  auto* bridge_listen_edit = control<QLineEdit>("bridgeListen");
  auto* bridge_forward_edit = control<QLineEdit>("bridgeForwardTo");
  auto* bridge_iface_edit = control<QLineEdit>("bridgeInterface");
  auto* bridge_encrypt_box = control<QCheckBox>("bridgeEncrypt");
  auto* bridge_find_button = control<QPushButton>("bridgeFind");
  auto* bridge_claim_button = control<QPushButton>("bridgeClaim");
  auto* bridge_apply_button = control<QPushButton>("bridgeApply");
  auto* bridge_calibrate_button = control<QPushButton>("bridgeCalibrate");
  auto* bridge_state_line = control<QLabel>("bridgeState");
  auto* bridge_token_line = control<QLabel>("bridgeToken");
  auto* calibration_tile = control<QLabel>("tileCalibration");

  check(bridge_address_edit != nullptr && bridge_listen_edit != nullptr
            && bridge_forward_edit != nullptr && bridge_iface_edit != nullptr
            && bridge_encrypt_box != nullptr && bridge_find_button != nullptr
            && bridge_claim_button != nullptr && bridge_apply_button != nullptr
            && bridge_calibrate_button != nullptr
            && bridge_state_line != nullptr && bridge_token_line != nullptr
            && calibration_tile != nullptr,
        "the bridge panel is missing a control");
  check(bridge_address_edit->text() == QStringLiteral("10.9.0.2"),
        "the bridge address did not take set_config");
  check(bridge_listen_edit->text() == QStringLiteral("rist://0.0.0.0:6000")
            && bridge_forward_edit->text()
                == QStringLiteral("rist://10.9.0.1:6000")
            && bridge_iface_edit->text() == QStringLiteral("eth1"),
        "a bridge link field did not take set_config");
  check(bridge_encrypt_box->isChecked(),
        "the WAN encryption checkbox did not take set_config");
  check(bridge_token_line->text() == QStringLiteral("no token"),
        "the pair token line did not start at no token");
  check(calibration_tile->text() == QStringLiteral("no calibration"),
        "the calibration tile did not start empty");

  // Nothing found yet: Find is the only live action, and the rest say why.
  check(bridge_find_button->isEnabled() && !bridge_claim_button->isEnabled()
            && !bridge_apply_button->isEnabled(),
        "the bridge actions did not follow a bridge that was never found");
  check(!bridge_claim_button->toolTip().isEmpty()
            && !bridge_apply_button->toolTip().isEmpty(),
        "a disabled bridge action did not say why");

  // -- one bridge address edit, one patch ------------------------------
  sink.calls = 0;
  sink.last.clear();
  bridge_address_edit->setText(QStringLiteral("bridge.lan.test"));
  bridge_address_edit->editingFinished();
  const std::optional<core::config_patch> bridge_patch =
      core::config_patch_from_json(sink.last);
  check(sink.calls == 1,
        "the bridge address edit did not dispatch exactly one patch");
  check(bridge_patch.has_value()
            && core::config_patch_field_count(*bridge_patch) == 1
            && bridge_patch->bridge_address.has_value()
            && *bridge_patch->bridge_address == "bridge.lan.test",
        "the bridge address patch carried more than its one field");

  // -- Find goes down on dispatch and comes back on the next report ----
  bridge_find_button->click();
  QCoreApplication::processEvents();
  check(bridge_finds == 1, "Find did not dispatch its verb");
  check(!bridge_find_button->isEnabled(),
        "Find stayed enabled while its request was in flight");
  ui->set_bridge_message("Looking for a bridge...", false);
  QCoreApplication::processEvents();
  check(bridge_find_button->isEnabled(),
        "Find did not come back when the next report arrived");

  // -- a discovered bridge allows Claim, not Apply ---------------------
  ui->set_bridge_discovered(
      "bridge-7c1e", "10.9.0.2", "bridge-7c1e - virgin", false);
  QCoreApplication::processEvents();
  check(bridge_claim_button->isEnabled() && !bridge_apply_button->isEnabled(),
        "a found bridge did not leave Claim as the next action");
  check(!bridge_apply_button->toolTip().isEmpty(),
        "Apply did not say why it was still shut");
  check(bridge_state_line->text().contains(QStringLiteral("virgin")),
        "the bridge state line did not take the report");
  check(bridge_address_edit->text() == QStringLiteral("10.9.0.2"),
        "the discovered address did not reach the field");

  bridge_claim_button->click();
  QCoreApplication::processEvents();
  check(bridge_claims == 1, "Claim did not dispatch its verb");
  ui->set_bridge_message("Claiming...", false);
  QCoreApplication::processEvents();

  // -- the pair token is a fact the pane holds, never a value ----------
  const QString pair = QStringLiteral("bpt-9a4e7c2d51");
  ui->set_bridge_token(pair.toStdString());
  QCoreApplication::processEvents();
  check(bridge_token_line->text() == QStringLiteral("pair token set"),
        "the pair token line did not follow set_bridge_token");
  check(bridge_apply_button->isEnabled() && !bridge_claim_button->isEnabled(),
        "a held pair token did not leave Apply as the next action");
  check(widget_mentions(pair) == 0, "the supplied pair token reached a widget");

  // -- Calibrate links follows set_bridge_calibrate_enabled ------------
  ui->set_bridge_calibrate_enabled(false);
  QCoreApplication::processEvents();
  check(!bridge_calibrate_button->isEnabled(),
        "Calibrate links stayed live when the orchestrator said no");
  check(!bridge_calibrate_button->toolTip().isEmpty(),
        "a disabled Calibrate links did not say why");
  ui->set_bridge_calibrate_enabled(true);
  QCoreApplication::processEvents();
  check(bridge_calibrate_button->isEnabled(),
        "Calibrate links stayed shut when the orchestrator said yes");
  check(bridge_calibrate_button->toolTip().isEmpty(),
        "an enabled Calibrate links still carried a reason");

  // -- the calibration tile carries the verdict ------------------------
  ui->set_bridge_calibration("carries 6000 + 12% overhead", false);
  QCoreApplication::processEvents();
  check(calibration_tile->text().startsWith(
            QStringLiteral("carries 6000 + 12% overhead")),
        "the calibration tile did not take the verdict");
  check(
      calibration_tile->text().contains(QStringLiteral("before this session")),
      "the tile did not say the verdict predates the session");
  ui->set_bridge_calibration("", false);
  QCoreApplication::processEvents();
  check(calibration_tile->text() == QStringLiteral("no calibration"),
        "an empty verdict did not read as no calibration");

  // -- the link fields and Encrypt are refused while not idle ----------
  ui->set_status(streaming);
  QCoreApplication::processEvents();
  check(!bridge_listen_edit->isEnabled() && !bridge_forward_edit->isEnabled()
            && !bridge_iface_edit->isEnabled()
            && !bridge_encrypt_box->isEnabled(),
        "a bridge link field stayed live while streaming");
  check(!bridge_listen_edit->toolTip().isEmpty(),
        "a refused link field did not say why");
  ui->set_status(idle);
  QCoreApplication::processEvents();
  check(bridge_listen_edit->isEnabled() && bridge_iface_edit->isEnabled()
            && bridge_encrypt_box->isEnabled(),
        "the bridge link fields did not come back when idle");

  // -- a bridged session has no bond rows -----------------------------
  core::status_snapshot bridged = idle;
  bridged.bridge_present = true;
  ui->set_status(bridged);
  QCoreApplication::processEvents();
  check(!bond_note->isHidden(),
        "a bridged session did not say the router owns the bond");
  check(bond_weights().isEmpty(), "a bridged session kept the bond rows");
  check(bridge_chip != nullptr && !bridge_chip->isHidden()
            && bridge_chip->text() == QStringLiteral("bridge present"),
        "the bridge chip did not follow bridge_present");

  // The second door to the same rule: the picker refuses, and says why.
  auto* uplinks_dialog = window() == nullptr
      ? nullptr
      : window()->findChild<QDialog*>(QStringLiteral("uplinksDialog"));
  check(uplinks_dialog == nullptr, "a dialog outlived the last test");
  ui->edit_uplinks();
  QCoreApplication::processEvents();
  auto* refused_ui = window() == nullptr
      ? nullptr
      : window()->findChild<QDialog*>(QStringLiteral("uplinksDialog"));
  check(refused_ui == nullptr || !refused_ui->isVisible(),
        "the uplinks dialog opened in a bridged session");
  auto* status_line = control<QLabel>("statusMessage");
  check(status_line != nullptr
            && status_line->text().contains(QStringLiteral("router")),
        "a refused uplinks dialog did not say why");

  bridged.bridge_present = false;
  ui->set_status(bridged);
  QCoreApplication::processEvents();
  check(bond_weights().size() == 2,
        "the bond rows did not come back when the bridge went away");
  check(bond_note->isHidden(), "the bond note outlived the bridge");
  check(bridge_chip->isHidden(), "the bridge chip outlived the bridge");

  // -- one bond weight edit, one patch, one leg -----------------------
  QLineEdit* wan1 = bond_weight("wan-1");
  check(wan1 != nullptr && wan1->text() == QStringLiteral("120"),
        "the bond row did not show the leg's weight");
  sink.calls = 0;
  sink.last.clear();
  if (wan1 != nullptr) {
    wan1->setText(QStringLiteral("90"));
    wan1->editingFinished();
  }
  const std::optional<core::config_patch> weight =
      core::config_patch_from_json(sink.last);
  check(sink.calls == 1,
        "the bond weight edit did not dispatch exactly one patch");
  check(weight.has_value() && core::config_patch_field_count(*weight) == 1
            && weight->uplinks.has_value() && weight->uplinks->size() == 1
            && (*weight->uplinks)[0].name == "wan-1"
            && (*weight->uplinks)[0].fixed_weight == 90,
        "the bond weight patch carried more than its one leg");

  // -- the uplinks dialog: legs, add, remove, and Measure all ----------
  ui->set_adapter_roster(
      {{"wan-1", "10.0.0.11"}, {"wan-2", "10.0.0.12"}, {"wan-3", "10.0.0.13"}});
  QCoreApplication::processEvents();
  ui->edit_uplinks();
  QCoreApplication::processEvents();
  auto* picker = window() == nullptr
      ? nullptr
      : window()->findChild<QDialog*>(QStringLiteral("uplinksDialog"));
  check(picker != nullptr && picker->isVisible(),
        "the uplinks dialog did not open in an unbridged session");

  const QList<QLineEdit*> leg_weights = picker == nullptr
      ? QList<QLineEdit*> {}
      : picker->findChildren<QLineEdit*>(QStringLiteral("uplinkWeight"));
  check(leg_weights.size() == 2, "the dialog did not list the configured legs");

  // One leg's weight travels as one leg in one patch.
  QLineEdit* wan2_weight = nullptr;
  for (QLineEdit* edit : leg_weights) {
    if (edit->property("leg").toString() == QStringLiteral("wan-2")) {
      wan2_weight = edit;
    }
  }
  check(wan2_weight != nullptr && wan2_weight->text() == QStringLiteral("80"),
        "the dialog did not show a leg's weight");
  sink.calls = 0;
  sink.last.clear();
  if (wan2_weight != nullptr) {
    wan2_weight->setText(QStringLiteral("70"));
    wan2_weight->editingFinished();
  }
  const std::optional<core::config_patch> dialog_weight =
      core::config_patch_from_json(sink.last);
  check(sink.calls == 1,
        "the dialog weight edit did not dispatch exactly one patch");
  check(dialog_weight.has_value()
            && core::config_patch_field_count(*dialog_weight) == 1
            && dialog_weight->uplinks.has_value()
            && dialog_weight->uplinks->size() == 1
            && (*dialog_weight->uplinks)[0].name == "wan-2"
            && (*dialog_weight->uplinks)[0].fixed_weight == 70,
        "the dialog weight patch carried more than its one leg");

  // Adding comes from the roster, through the same patch channel.
  auto* adapter_choice = picker == nullptr
      ? nullptr
      : picker->findChild<QComboBox*>(QStringLiteral("uplinkAdapter"));
  auto* add_weight = picker == nullptr
      ? nullptr
      : picker->findChild<QLineEdit*>(QStringLiteral("uplinkAddWeight"));
  auto* add_button = picker == nullptr
      ? nullptr
      : picker->findChild<QPushButton*>(QStringLiteral("uplinkAdd"));
  check(adapter_choice != nullptr
            && adapter_choice->findData(QStringLiteral("wan-3")) >= 0,
        "the dialog's add list did not come from the roster");
  sink.calls = 0;
  sink.last.clear();
  if (adapter_choice != nullptr && add_weight != nullptr
      && add_button != nullptr) {
    adapter_choice->setCurrentIndex(
        adapter_choice->findData(QStringLiteral("wan-3")));
    add_weight->setText(QStringLiteral("50"));
    add_button->click();
  }
  QCoreApplication::processEvents();
  const std::optional<core::config_patch> added =
      core::config_patch_from_json(sink.last);
  check(sink.calls == 1, "Add did not dispatch exactly one patch");
  check(added.has_value() && added->uplinks.has_value()
            && added->uplinks->size() == 1
            && (*added->uplinks)[0].name == "wan-3"
            && (*added->uplinks)[0].fixed_weight == 50,
        "Add did not travel as one weighted leg");

  // Removing is the same channel with the weight left out.
  QPushButton* remove_wan1 = nullptr;
  for (QPushButton* button : picker == nullptr
           ? QList<QPushButton*> {}
           : picker->findChildren<QPushButton*>(QStringLiteral("uplinkRemove")))
  {
    if (button->property("leg").toString() == QStringLiteral("wan-1")) {
      remove_wan1 = button;
    }
  }
  check(remove_wan1 != nullptr, "the dialog has no Remove for a leg");
  sink.calls = 0;
  sink.last.clear();
  if (remove_wan1 != nullptr) {
    remove_wan1->click();
  }
  QCoreApplication::processEvents();
  const std::optional<core::config_patch> removed =
      core::config_patch_from_json(sink.last);
  check(sink.calls == 1, "Remove did not dispatch exactly one patch");
  check(removed.has_value() && removed->uplinks.has_value()
            && removed->uplinks->size() == 1
            && (*removed->uplinks)[0].name == "wan-1"
            && !(*removed->uplinks)[0].fixed_weight.has_value(),
        "Remove did not travel as a bare leg name");
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  const QList<QLineEdit*> after_remove = picker == nullptr
      ? QList<QLineEdit*> {}
      : picker->findChildren<QLineEdit*>(QStringLiteral("uplinkWeight"));
  check(after_remove.size() == 2,
        "the dialog rows did not follow the removed leg");

  // Measure all: the dialog goes first, the supplied callback runs once.
  auto* measure_button = picker == nullptr
      ? nullptr
      : picker->findChild<QPushButton*>(QStringLiteral("uplinkMeasureAll"));
  check(measure_button != nullptr && measure_button->isEnabled(),
        "the dialog has no live Measure all");
  if (measure_button != nullptr) {
    measure_button->click();
  }
  check(measures == 1,
        "Measure all did not invoke the supplied callback exactly once");
  check(picker != nullptr && !picker->isVisible(),
        "the dialog was still open while measuring");
  QCoreApplication::processEvents();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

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

  // A missing resource leaves an unstyled window that no other check would see.
  const QString sheet =
      window() == nullptr ? QString() : window()->styleSheet();
  check(!sheet.isEmpty(),
        "the theme stylesheet is empty (:/theme.qss missing)");
  check(sheet.contains(QStringLiteral("QWidget#rail")),
        "the theme stylesheet did not carry the console palette");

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
