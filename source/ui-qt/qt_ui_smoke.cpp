// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// Builds the window and spins the loop with no display: the only runtime proof
// this environment can give. CTest supplies QT_QPA_PLATFORM=offscreen.

#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QEvent>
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
        for (core::leg_weight& current : *model.uplinks) {
          if (current.name == leg.name) {
            current.fixed_weight = leg.fixed_weight;
            found = true;
          }
        }
        if (!found) {
          model.uplinks->push_back(leg);
        }
      }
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
  config.rist_address = std::string("rist://10.9.0.14:5000");
  config.backplane_url = std::string("https://backplane.test");
  config.encoder_name = std::string("enc-01");
  config.mpegts_alignment = 3;
  config.uplinks.emplace();
  config.uplinks->push_back({"wan-1", 120});
  config.uplinks->push_back({"wan-2", 80});
  ui->set_config(config);
  // The sink is main: its model is what a later patch is merged into.
  sink.model = config;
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
