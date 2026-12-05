// SPDX-License-Identifier: GPL-3.0-or-later
// BlueZ and obexd part of the service tests: python-dbusmock's bluez5
// template on the private system bus and tests/dbusmock/bluez5_obex_lcos.py
// on the session bus. The pairing agent is driven the way bluetoothd drives
// it, by calling its Agent1 methods from a second connection.

#include "backends/bluez_client.hpp"
#include "backends/bt_agent.hpp"
#include "logic/bluetooth_model.hpp"

#include <gio/gio.h>
#include <glib/gstdio.h>

#include <cstdlib>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <string>

namespace {

int failures = 0;

void expect(bool condition, const char* file, int line, const char* text) {
  if (!condition) {
    std::cerr << file << ":" << line << "  " << text << "\n";
    ++failures;
  }
}

#define EXPECT(cond) expect((cond), __FILE__, __LINE__, #cond)

bool spin_until(const std::function<bool()>& done, int ms = 5000) {
  const gint64 end = g_get_monotonic_time() + ms * 1000;
  while (!done() && g_get_monotonic_time() < end) {
    g_main_context_iteration(nullptr, FALSE);
    g_usleep(2000);
  }
  return done();
}

GVariant* call(GBusType type, const char* name, const char* path, const char* iface, const char* method,
               GVariant* args) {
  GDBusConnection* bus = g_bus_get_sync(type, nullptr, nullptr);
  GError* error = nullptr;
  GVariant* reply = g_dbus_connection_call_sync(bus, name, path, iface, method, args, nullptr,
                                                G_DBUS_CALL_FLAGS_NONE, 5000, nullptr, &error);
  if (reply == nullptr) {
    std::cerr << method << ": " << (error != nullptr ? error->message : "?") << "\n";
    g_clear_error(&error);
  }
  g_object_unref(bus);
  return reply;
}

std::string first_string(GVariant* reply) {
  std::string out;
  if (reply != nullptr) {
    GVariant* child = g_variant_get_child_value(reply, 0);
    if (g_variant_is_of_type(child, G_VARIANT_TYPE_STRING) || g_variant_is_of_type(child, G_VARIANT_TYPE_OBJECT_PATH)) {
      out = g_variant_get_string(child, nullptr);
    }
    g_variant_unref(child);
    g_variant_unref(reply);
  }
  return out;
}

int mock_calls(const char* path, const char* method) {
  GVariant* reply = call(G_BUS_TYPE_SYSTEM, "org.bluez", path, "org.freedesktop.DBus.Mock", "GetMethodCalls",
                         g_variant_new("(s)", method));
  if (reply == nullptr) {
    return -1;
  }
  GVariant* calls = g_variant_get_child_value(reply, 0);
  const int count = static_cast<int>(g_variant_n_children(calls));
  g_variant_unref(calls);
  g_variant_unref(reply);
  return count;
}

const lcos::BtDevice* find_device(const lcos::BtSnapshot& snapshot, const std::string& address) {
  for (const auto& device : snapshot.devices) {
    if (device.address == address) {
      return &device;
    }
  }
  return nullptr;
}

// Answers like a person would, or holds the prompt open for the Cancel test.
class ScriptPrompter : public lcos::BtPrompter {
 public:
  std::string pin = "0000";
  unsigned passkey = 123456;
  bool yes = true;
  bool hold = false;
  std::map<int, std::string> open;
  std::string shown;
  int asked = 0;

  void ask_pin(int id, const std::string& device, std::function<void(bool, std::string)> done) override {
    ++asked;
    if (hold) {
      open[id] = "pin " + device;
      return;
    }
    done(!pin.empty(), pin);
  }
  void ask_passkey(int, const std::string&, std::function<void(bool, unsigned)> done) override {
    ++asked;
    done(true, passkey);
  }
  void ask_yes_no(int id, const std::string& title, const std::string&, std::function<void(bool)> done) override {
    ++asked;
    if (hold) {
      open[id] = title;
      return;
    }
    done(yes);
  }
  void show_code(int, const std::string&, const std::string& code) override { shown = code; }
  void close(int id) override { open.erase(id); }
};

// Calls the agent from a second connection, as bluetoothd would.
struct AgentCall {
  bool done = false;
  GVariant* reply = nullptr;
  std::string error;
};

void agent_call(GDBusConnection* from, const std::string& agent_bus, const char* iface, const char* path,
                const char* method, GVariant* args, AgentCall& out) {
  g_dbus_connection_call(
      from, agent_bus.c_str(), path, iface, method, args, nullptr, G_DBUS_CALL_FLAGS_NONE, 5000, nullptr,
      [](GObject* source, GAsyncResult* result, gpointer user) {
        auto* result_out = static_cast<AgentCall*>(user);
        GError* error = nullptr;
        result_out->reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
        if (error != nullptr) {
          gchar* remote = g_dbus_error_get_remote_error(error);
          result_out->error = remote != nullptr ? remote : error->message;
          g_free(remote);
          g_error_free(error);
        }
        result_out->done = true;
      },
      &out);
}

void test_client(lcos::BluezClient& client, const std::string& adapter_path) {
  lcos::BtSnapshot snapshot = client.snapshot(false);
  EXPECT(snapshot.service);
  EXPECT(snapshot.adapter);
  EXPECT(snapshot.adapter_info.path == adapter_path);
  EXPECT(snapshot.adapter_info.discoverable_timeout == 180);

  EXPECT(client.set_discoverable_timeout(adapter_path, 600).empty());
  EXPECT(client.snapshot(false).adapter_info.discoverable_timeout == 600);
  EXPECT(client.set_discoverable_timeout(adapter_path, 0).empty());
  EXPECT(client.snapshot(false).adapter_info.discoverable_timeout == 0);

  const lcos::BtDevice* phone = find_device(snapshot, "11:22:33:44:55:66");
  EXPECT(phone != nullptr);
  if (phone == nullptr) {
    return;
  }
  const std::string path = phone->path;
  EXPECT(phone->name == "Test Phone");
  EXPECT(!phone->paired);
  EXPECT(!lcos::bluetooth_can_receive_files(*phone));

  EXPECT(client.set_alias(path, "Kitchen Phone").empty());
  EXPECT(find_device(client.snapshot(false), "11:22:33:44:55:66")->name == "Kitchen Phone");
  EXPECT(!client.set_alias(path, "   ").empty());

  // Pretend the phone has the Object Push service.
  GVariant* uuids = g_variant_new_strv((const gchar* const[]){"00001105-0000-1000-8000-00805f9b34fb", nullptr}, -1);
  GVariant* set = call(G_BUS_TYPE_SYSTEM, "org.bluez", path.c_str(), "org.freedesktop.DBus.Properties", "Set",
                       g_variant_new("(ssv)", "org.bluez.Device1", "UUIDs", uuids));
  EXPECT(set != nullptr);
  if (set != nullptr) {
    g_variant_unref(set);
  }
  EXPECT(lcos::bluetooth_can_receive_files(*find_device(client.snapshot(false), "11:22:33:44:55:66")));

  bool paired_done = false;
  std::string pair_error = "unset";
  client.pair_device_async(path, [&](const std::string& error) {
    pair_error = error;
    paired_done = true;
  });
  EXPECT(spin_until([&] { return paired_done; }));
  EXPECT(pair_error.empty());
  EXPECT(find_device(client.snapshot(false), "11:22:33:44:55:66")->paired);

  // A device that went away reports an error in words.
  paired_done = false;
  client.pair_device_async("/org/bluez/hci0/dev_00_00_00_00_00_00", [&](const std::string& error) {
    pair_error = error;
    paired_done = true;
  });
  EXPECT(spin_until([&] { return paired_done; }));
  EXPECT(!pair_error.empty());

  // Send a file through obexd's Object Push profile.
  gchar* dir = g_dir_make_tmp("lcos-bt-XXXXXX", nullptr);
  const std::string file = std::string(dir) + "/notes.txt";
  std::ofstream(file) << "LCOS Bluetooth test\n";
  std::string transfer;
  std::string session;
  const std::string send_error = client.send_file("11:22:33:44:55:66", file, &transfer, &session);
  EXPECT(send_error.empty());
  EXPECT(!transfer.empty());
  EXPECT(!session.empty());
  unsigned long long sent = 0;
  unsigned long long size = 0;
  EXPECT(client.transfer_status(transfer, &sent, &size) == "complete");
  EXPECT(size == 20);
  EXPECT(sent == 20);
  client.end_session(session);
  EXPECT(client.transfer_status("/org/bluez/obex/client/none", &sent, &size) == "gone");
  EXPECT(!client.send_file("11:22:33:44:55:66", std::string(dir) + "/missing", &transfer, &session).empty());
  g_unlink(file.c_str());
  g_rmdir(dir);
  g_free(dir);
}

void test_agent(const std::string& device_path) {
  gchar* receive = g_dir_make_tmp("lcos-bt-in-XXXXXX", nullptr);
  auto prompter_owned = std::make_unique<ScriptPrompter>();
  ScriptPrompter* prompter = prompter_owned.get();
  {
    lcos::BluetoothAgent agent(std::move(prompter_owned), receive);
    std::string error;
    EXPECT(agent.start(&error));
    EXPECT(spin_until([&] { return agent.registered() && agent.obex_registered(); }));
    EXPECT(agent.last_error().empty());
    EXPECT(mock_calls("/org/bluez", "RegisterAgent") == 1);
    EXPECT(mock_calls("/org/bluez", "RequestDefaultAgent") == 1);
    EXPECT(first_string(call(G_BUS_TYPE_SESSION, "org.bluez.obex", "/", "org.bluez.obex.Mock", "AgentPath",
                             nullptr)) == lcos::BluetoothAgent::kObexAgentPath);

    GDBusConnection* system = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, nullptr);
    const std::string agent_bus = g_dbus_connection_get_unique_name(system);
    GDBusConnection* bluetoothd = g_dbus_connection_new_for_address_sync(
        std::getenv("DBUS_SYSTEM_BUS_ADDRESS"),
        static_cast<GDBusConnectionFlags>(G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                                          G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION),
        nullptr, nullptr, nullptr);
    EXPECT(bluetoothd != nullptr);
    const char* kIface = "org.bluez.Agent1";
    const char* kPath = lcos::BluetoothAgent::kAgentPath;

    AgentCall pin;
    agent_call(bluetoothd, agent_bus, kIface, kPath, "RequestPinCode", g_variant_new("(o)", device_path.c_str()), pin);
    EXPECT(spin_until([&] { return pin.done; }));
    EXPECT(first_string(pin.reply) == "0000");
    pin.reply = nullptr;

    AgentCall passkey;
    agent_call(bluetoothd, agent_bus, kIface, kPath, "RequestPasskey", g_variant_new("(o)", device_path.c_str()),
               passkey);
    EXPECT(spin_until([&] { return passkey.done; }));
    if (passkey.reply != nullptr) {
      guint32 value = 0;
      g_variant_get(passkey.reply, "(u)", &value);
      EXPECT(value == 123456);
    }

    AgentCall confirm;
    agent_call(bluetoothd, agent_bus, kIface, kPath, "RequestConfirmation",
               g_variant_new("(ou)", device_path.c_str(), 42u), confirm);
    EXPECT(spin_until([&] { return confirm.done; }));
    EXPECT(confirm.error.empty());

    prompter->yes = false;
    AgentCall reject;
    agent_call(bluetoothd, agent_bus, kIface, kPath, "RequestConfirmation",
               g_variant_new("(ou)", device_path.c_str(), 42u), reject);
    EXPECT(spin_until([&] { return reject.done; }));
    EXPECT(reject.error == "org.bluez.Error.Rejected");

    AgentCall display;
    agent_call(bluetoothd, agent_bus, kIface, kPath, "DisplayPasskey",
               g_variant_new("(ouq)", device_path.c_str(), 7u, static_cast<guint16>(0)), display);
    EXPECT(spin_until([&] { return display.done; }));
    EXPECT(prompter->shown == "000007");

    // bluetoothd cancels a request that is still on screen.
    prompter->hold = true;
    AgentCall held;
    agent_call(bluetoothd, agent_bus, kIface, kPath, "RequestPinCode", g_variant_new("(o)", device_path.c_str()), held);
    EXPECT(spin_until([&] { return agent.pending() == 1; }));
    EXPECT(prompter->open.size() == 1);
    AgentCall cancel;
    agent_call(bluetoothd, agent_bus, kIface, kPath, "Cancel", nullptr, cancel);
    EXPECT(spin_until([&] { return cancel.done && held.done; }));
    EXPECT(held.error == "org.bluez.Error.Canceled");
    EXPECT(prompter->open.empty());
    EXPECT(agent.pending() == 0);
    prompter->hold = false;

    // An incoming file: obexd asks, the agent says where to save it.
    prompter->yes = true;
    GDBusConnection* session = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    const std::string session_name = g_dbus_connection_get_unique_name(session);
    auto last_push = [] {
      GVariant* reply = call(G_BUS_TYPE_SESSION, "org.bluez.obex", "/", "org.bluez.obex.Mock", "LastPush", nullptr);
      std::pair<std::string, std::string> out;
      if (reply != nullptr) {
        const gchar* state = nullptr;
        const gchar* detail = nullptr;
        g_variant_get(reply, "(&s&s)", &state, &detail);
        out = {state, detail};
        g_variant_unref(reply);
      }
      return out;
    };
    // IncomingPush returns before obexd's mock hears back, so spin for the answer.
    GVariant* push = nullptr;
    g_dbus_connection_call(session, "org.bluez.obex", "/", "org.bluez.obex.Mock", "IncomingPush",
                           g_variant_new("(sts)", "photo.jpg", static_cast<guint64>(1024), session_name.c_str()),
                           nullptr, G_DBUS_CALL_FLAGS_NONE, 5000, nullptr,
                           [](GObject* source, GAsyncResult* result, gpointer user) {
                             *static_cast<GVariant**>(user) =
                                 g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, nullptr);
                           },
                           &push);
    EXPECT(spin_until([&] { return push != nullptr && last_push().first == "accepted"; }));
    EXPECT(last_push().second == std::string(receive) + "/photo.jpg");

    prompter->yes = false;
    GVariant* push2 = nullptr;
    g_dbus_connection_call(session, "org.bluez.obex", "/", "org.bluez.obex.Mock", "IncomingPush",
                           g_variant_new("(sts)", "virus.exe", static_cast<guint64>(10), session_name.c_str()),
                           nullptr, G_DBUS_CALL_FLAGS_NONE, 5000, nullptr,
                           [](GObject* source, GAsyncResult* result, gpointer user) {
                             *static_cast<GVariant**>(user) =
                                 g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, nullptr);
                           },
                           &push2);
    EXPECT(spin_until([&] { return push2 != nullptr && last_push().first == "rejected"; }));
    EXPECT(last_push().second == "org.bluez.obex.Error.Rejected");
    if (push != nullptr) {
      g_variant_unref(push);
    }
    if (push2 != nullptr) {
      g_variant_unref(push2);
    }

    for (AgentCall* done : {&pin, &passkey, &confirm, &display, &cancel, &held, &reject}) {
      if (done->reply != nullptr) {
        g_variant_unref(done->reply);
      }
    }
    g_object_unref(session);
    if (bluetoothd != nullptr) {
      g_object_unref(bluetoothd);
    }
    g_object_unref(system);
  }
  // The destructor unregisters from both daemons.
  EXPECT(mock_calls("/org/bluez", "UnregisterAgent") == 1);
  EXPECT(first_string(call(G_BUS_TYPE_SESSION, "org.bluez.obex", "/", "org.bluez.obex.Mock", "AgentPath", nullptr))
             .empty());
  g_rmdir(receive);
  g_free(receive);
}

}  // namespace

int run_bluetooth_service_tests() {
  failures = 0;
  const std::string adapter = first_string(call(G_BUS_TYPE_SYSTEM, "org.bluez", "/", "org.bluez.Mock", "AddAdapter",
                                                g_variant_new("(ss)", "hci0", "lcos-test")));
  const std::string device = first_string(call(G_BUS_TYPE_SYSTEM, "org.bluez", "/", "org.bluez.Mock", "AddDevice",
                                               g_variant_new("(sss)", "hci0", "11:22:33:44:55:66", "Test Phone")));
  EXPECT(!adapter.empty());
  EXPECT(!device.empty());
  if (adapter.empty() || device.empty()) {
    return failures;
  }
  lcos::BluezClient client;
  test_client(client, adapter);
  test_agent(device);
  EXPECT(!lcos::bluetooth_agent_running());
  return failures;
}
