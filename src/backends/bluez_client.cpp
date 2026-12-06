// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/bluez_client.hpp"

#include "logic/sample.hpp"

#include <gio/gio.h>

#include <memory>
#include <utility>

namespace lcos {
namespace {

constexpr const char* kService = "org.bluez";
constexpr const char* kAdapter = "org.bluez.Adapter1";
constexpr const char* kDevice = "org.bluez.Device1";
constexpr const char* kProperties = "org.freedesktop.DBus.Properties";

std::string take_error(GError* error, const char* fallback) {
  std::string text = fallback != nullptr ? fallback : "Bluetooth request failed.";
  if (error != nullptr) {
    if (error->message != nullptr && error->message[0] != '\0') {
      text = error->message;
    }
    g_error_free(error);
  }
  return text;
}

GDBusConnection* system_bus(std::string* error) {
  GError* gerror = nullptr;
  GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, &gerror);
  if (bus == nullptr && error != nullptr) {
    *error = take_error(gerror, "The system bus is not available.");
  }
  return bus;
}

std::string call(const std::string& path, const char* interface, const char* method, GVariant* params,
                 int timeout_ms) {
  std::string error;
  GDBusConnection* bus = system_bus(&error);
  if (bus == nullptr) {
    if (params != nullptr) {
      g_variant_unref(params);
    }
    return error;
  }
  GError* gerror = nullptr;
  GVariant* reply = g_dbus_connection_call_sync(bus, kService, path.c_str(), interface, method, params,
                                                nullptr, G_DBUS_CALL_FLAGS_NONE, timeout_ms, nullptr,
                                                &gerror);
  g_object_unref(bus);
  if (reply == nullptr) {
    return bluetooth_plain_error(take_error(gerror, "Bluetooth refused that request."));
  }
  g_variant_unref(reply);
  return {};
}

// One BlueZ or obexd call that never blocks the window. done gets the reply
// (owned by the callee; may be null) and "" or a plain sentence.
struct AsyncCall {
  std::function<void(GVariant*, const std::string&)> done;
  std::string fallback;
};

void async_finished(GObject* source, GAsyncResult* result, gpointer user) {
  std::unique_ptr<AsyncCall> call(static_cast<AsyncCall*>(user));
  GError* gerror = nullptr;
  GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &gerror);
  std::string error;
  if (reply == nullptr) {
    error = bluetooth_plain_error(take_error(gerror, call->fallback.c_str()));
  }
  if (call->done) {
    call->done(reply, error);
  }
  if (reply != nullptr) {
    g_variant_unref(reply);
  }
}

void call_async(GBusType type, const char* service, const std::string& path, const char* interface,
                const char* method, GVariant* params, const GVariantType* reply_type, int timeout_ms,
                const char* fallback, std::function<void(GVariant*, const std::string&)> done) {
  GError* gerror = nullptr;
  GDBusConnection* bus = g_bus_get_sync(type, nullptr, &gerror);
  if (bus == nullptr) {
    if (params != nullptr) {
      g_variant_unref(g_variant_ref_sink(params));
    }
    const std::string error = bluetooth_plain_error(take_error(gerror, "The system bus is not available."));
    if (done) {
      done(nullptr, error);
    }
    return;
  }
  auto* call = new AsyncCall{std::move(done), fallback != nullptr ? fallback : "Bluetooth refused that request."};
  g_dbus_connection_call(bus, service, path.c_str(), interface, method, params, reply_type, G_DBUS_CALL_FLAGS_NONE,
                         timeout_ms, nullptr, async_finished, call);
  g_object_unref(bus);
}

// Runs done("") on the next main-loop turn (sample mode).
void Glib_idle(std::function<void(const std::string&)> done) {
  if (!done) {
    return;
  }
  auto* box = new std::function<void(const std::string&)>(std::move(done));
  g_idle_add_full(
      G_PRIORITY_DEFAULT_IDLE,
      [](gpointer user) -> gboolean {
        (*static_cast<std::function<void(const std::string&)>*>(user))({});
        return G_SOURCE_REMOVE;
      },
      box, [](gpointer user) { delete static_cast<std::function<void(const std::string&)>*>(user); });
}

std::string set_property(const std::string& path, const char* interface, const char* name,
                         GVariant* value) {
  return call(path, kProperties, "Set", g_variant_new("(ssv)", interface, name, value), 4000);
}

std::string variant_string(GVariant* dictionary, const char* key) {
  GVariant* value = g_variant_lookup_value(dictionary, key, G_VARIANT_TYPE_STRING);
  std::string text;
  if (value != nullptr) {
    const char* string = g_variant_get_string(value, nullptr);
    text = string != nullptr ? string : "";
    g_variant_unref(value);
  }
  return text;
}

bool variant_bool(GVariant* dictionary, const char* key) {
  GVariant* value = g_variant_lookup_value(dictionary, key, G_VARIANT_TYPE_BOOLEAN);
  const bool on = value != nullptr && g_variant_get_boolean(value) != FALSE;
  if (value != nullptr) {
    g_variant_unref(value);
  }
  return on;
}

BtSnapshot sample_snapshot() {
  BtSnapshot snapshot;
  snapshot.service = true;
  snapshot.adapter = true;
  snapshot.adapter_info.path = "/org/bluez/hci0";
  snapshot.adapter_info.name = "LCOS Computer";
  snapshot.adapter_info.address = "00:11:22:33:44:55";
  snapshot.adapter_info.powered = true;
  snapshot.adapter_info.discoverable = false;
  BtDevice phone;
  phone.path = "/org/bluez/hci0/dev_AA";
  phone.name = "Pocket Phone";
  phone.address = "AA:BB:CC:DD:EE:01";
  phone.icon = "phone";
  phone.paired = true;
  phone.connected = true;
  phone.trusted = true;
  phone.uuids = {"00001105-0000-1000-8000-00805f9b34fb", "0000111f-0000-1000-8000-00805f9b34fb"};
  BtDevice headset;
  headset.path = "/org/bluez/hci0/dev_BB";
  headset.name = "Headset";
  headset.address = "AA:BB:CC:DD:EE:02";
  headset.icon = "audio-headset";
  headset.paired = true;
  snapshot.devices.push_back(phone);
  snapshot.devices.push_back(headset);
  return snapshot;
}

}  // namespace

BtSnapshot BluezClient::snapshot(bool sample) const {
  if (sample) {
    return sample_snapshot();
  }
  BtSnapshot snapshot;
  std::string error;
  GDBusConnection* bus = system_bus(&error);
  if (bus == nullptr) {
    snapshot.error = "Bluetooth is not available.";
    return snapshot;
  }
  GError* gerror = nullptr;
  GVariant* reply = g_dbus_connection_call_sync(
      bus, kService, "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", nullptr,
      G_VARIANT_TYPE("(a{oa{sa{sv}}})"), G_DBUS_CALL_FLAGS_NONE, 2500, nullptr, &gerror);
  g_object_unref(bus);
  if (reply == nullptr) {
    const std::string message = take_error(gerror, "Bluetooth is not available.");
    const bool missing = message.find("refused") != std::string::npos || message.find("Spawn") != std::string::npos ||
                         message.find("NoReply") != std::string::npos ||
                         message.find("not provided") != std::string::npos ||
                         message.find("not found") != std::string::npos ||
                         message.find("No such") != std::string::npos ||
                         message.find("ServiceUnknown") != std::string::npos;
    snapshot.error = missing ? "Bluetooth is off or not available." : bluetooth_plain_error(message);
    return snapshot;
  }
  snapshot.service = true;
  GVariant* objects = g_variant_get_child_value(reply, 0);
  GVariantIter iter;
  g_variant_iter_init(&iter, objects);
  const char* path = nullptr;
  GVariant* interfaces = nullptr;
  while (g_variant_iter_loop(&iter, "{&o@a{sa{sv}}}", &path, &interfaces)) {
    GVariant* adapter = g_variant_lookup_value(interfaces, kAdapter, G_VARIANT_TYPE("a{sv}"));
    if (adapter != nullptr && !snapshot.adapter) {
      snapshot.adapter = true;
      snapshot.adapter_info.path = path != nullptr ? path : "";
      snapshot.adapter_info.name = variant_string(adapter, "Alias");
      if (snapshot.adapter_info.name.empty()) {
        snapshot.adapter_info.name = variant_string(adapter, "Name");
      }
      snapshot.adapter_info.address = variant_string(adapter, "Address");
      snapshot.adapter_info.powered = variant_bool(adapter, "Powered");
      snapshot.adapter_info.discoverable = variant_bool(adapter, "Discoverable");
      if (GVariant* timeout = g_variant_lookup_value(adapter, "DiscoverableTimeout", G_VARIANT_TYPE_UINT32)) {
        snapshot.adapter_info.discoverable_timeout = g_variant_get_uint32(timeout);
        g_variant_unref(timeout);
      }
      g_variant_unref(adapter);
    } else if (adapter != nullptr) {
      g_variant_unref(adapter);
    }
    GVariant* device = g_variant_lookup_value(interfaces, kDevice, G_VARIANT_TYPE("a{sv}"));
    if (device != nullptr) {
      BtDevice row;
      row.path = path != nullptr ? path : "";
      row.name = variant_string(device, "Alias");
      if (row.name.empty()) {
        row.name = variant_string(device, "Name");
      }
      if (row.name.empty()) {
        row.name = variant_string(device, "Address");
      }
      row.address = variant_string(device, "Address");
      row.icon = variant_string(device, "Icon");
      row.paired = variant_bool(device, "Paired");
      row.connected = variant_bool(device, "Connected");
      row.trusted = variant_bool(device, "Trusted");
      if (GVariant* uuids = g_variant_lookup_value(device, "UUIDs", G_VARIANT_TYPE_STRING_ARRAY)) {
        gsize count = 0;
        const gchar** list = g_variant_get_strv(uuids, &count);
        for (gsize index = 0; index < count; ++index) {
          row.uuids.emplace_back(list[index]);
        }
        g_free(list);
        g_variant_unref(uuids);
      }
      snapshot.devices.push_back(std::move(row));
      g_variant_unref(device);
    }
  }
  g_variant_unref(objects);
  g_variant_unref(reply);
  if (!snapshot.adapter) {
    snapshot.error = "No Bluetooth adapter is available.";
  }
  return snapshot;
}

std::string BluezClient::set_powered(const std::string& adapter, bool on) {
  if (adapter.empty()) {
    return "No Bluetooth adapter is available.";
  }
  return set_property(adapter, kAdapter, "Powered", g_variant_new_boolean(on));
}

std::string BluezClient::set_discoverable(const std::string& adapter, bool on) {
  if (adapter.empty()) {
    return "No Bluetooth adapter is available.";
  }
  return set_property(adapter, kAdapter, "Discoverable", g_variant_new_boolean(on));
}

std::string BluezClient::set_name(const std::string& adapter, const std::string& name) {
  if (adapter.empty()) {
    return "No Bluetooth adapter is available.";
  }
  if (name.empty()) {
    return "The adapter needs a name.";
  }
  return set_property(adapter, kAdapter, "Alias", g_variant_new_string(name.c_str()));
}

std::string BluezClient::start_discovery(const std::string& adapter) {
  if (adapter.empty()) {
    return "No Bluetooth adapter is available.";
  }
  return call(adapter, kAdapter, "StartDiscovery", nullptr, 4000);
}

std::string BluezClient::stop_discovery(const std::string& adapter) {
  if (adapter.empty()) {
    return {};
  }
  return call(adapter, kAdapter, "StopDiscovery", nullptr, 4000);
}

std::string BluezClient::pair_device(const std::string& device) {
  return call(device, kDevice, "Pair", nullptr, 25000);
}

std::string BluezClient::connect_device(const std::string& device) {
  return call(device, kDevice, "Connect", nullptr, 20000);
}

std::string BluezClient::disconnect_device(const std::string& device) {
  return call(device, kDevice, "Disconnect", nullptr, 8000);
}

std::string BluezClient::set_trusted(const std::string& device, bool trusted) {
  return set_property(device, kDevice, "Trusted", g_variant_new_boolean(trusted));
}

std::string BluezClient::remove_device(const std::string& adapter, const std::string& device) {
  if (adapter.empty()) {
    return "No Bluetooth adapter is available.";
  }
  return call(adapter, kAdapter, "RemoveDevice", g_variant_new("(o)", device.c_str()), 8000);
}


std::string BluezClient::set_alias(const std::string& device, const std::string& alias) {
  const std::string invalid = bluetooth_alias_error(alias);
  if (!invalid.empty()) {
    return invalid;
  }
  if (settings_sample()) {
    return {};
  }
  return set_property(device, kDevice, "Alias", g_variant_new_string(alias.c_str()));
}

std::string BluezClient::set_discoverable_timeout(const std::string& adapter, unsigned seconds) {
  if (adapter.empty()) {
    return "No Bluetooth adapter is available.";
  }
  if (settings_sample()) {
    return {};
  }
  return set_property(adapter, kAdapter, "DiscoverableTimeout", g_variant_new_uint32(seconds));
}

namespace {

struct PairCall {
  std::function<void(const std::string&)> done;
};

void pair_finished(GObject* source, GAsyncResult* result, gpointer user) {
  auto* call = static_cast<PairCall*>(user);
  GError* gerror = nullptr;
  GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &gerror);
  std::string error;
  if (reply == nullptr) {
    error = take_error(gerror, "Pairing failed.");
    const std::string raw = error;
    if (error.find("AuthenticationCanceled") != std::string::npos ||
        error.find("AuthenticationRejected") != std::string::npos) {
      error = "Pairing was canceled.";
    } else if (error.find("AuthenticationFailed") != std::string::npos) {
      error = "Pairing failed. Check the code on both devices and try again.";
    } else if (error.find("AuthenticationTimeout") != std::string::npos ||
               error.find("Timeout") != std::string::npos) {
      error = "The device did not answer in time.";
    } else if (error.find("AlreadyExists") != std::string::npos) {
      error.clear();
    } else {
      error = bluetooth_plain_error(raw);
    }
  } else {
    g_variant_unref(reply);
  }
  if (call->done) {
    call->done(error);
  }
  delete call;
}

GDBusConnection* session_bus() { return g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr); }

constexpr const char* kObex = "org.bluez.obex";

}  // namespace

void BluezClient::pair_device_async(const std::string& device, std::function<void(const std::string&)> done) {
  if (settings_sample()) {
    if (done) {
      done({});
    }
    return;
  }
  std::string error;
  GDBusConnection* bus = system_bus(&error);
  if (bus == nullptr) {
    if (done) {
      done(error);
    }
    return;
  }
  auto* call = new PairCall{std::move(done)};
  // BlueZ waits up to 60 s for the user to compare codes on both devices.
  g_dbus_connection_call(bus, kService, device.c_str(), kDevice, "Pair", nullptr, nullptr, G_DBUS_CALL_FLAGS_NONE,
                         90000, nullptr, pair_finished, call);
  g_object_unref(bus);
}

std::string BluezClient::send_file(const std::string& address, const std::string& file, std::string* transfer,
                                   std::string* session) {
  if (settings_sample()) {
    return {};
  }
  GDBusConnection* bus = session_bus();
  if (bus == nullptr) {
    return "The session bus is not available.";
  }
  GVariantBuilder args;
  g_variant_builder_init(&args, G_VARIANT_TYPE("a{sv}"));
  g_variant_builder_add(&args, "{sv}", "Target", g_variant_new_string("opp"));
  GError* gerror = nullptr;
  GVariant* reply = g_dbus_connection_call_sync(bus, kObex, "/org/bluez/obex", "org.bluez.obex.Client1",
                                                "CreateSession", g_variant_new("(sa{sv})", address.c_str(), &args),
                                                G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NONE, 30000, nullptr,
                                                &gerror);
  if (reply == nullptr) {
    g_object_unref(bus);
    const std::string message = take_error(gerror, "Could not reach the device.");
    if (message.find("ServiceUnknown") != std::string::npos || message.find("not provided") != std::string::npos) {
      return "Sending files needs the Bluetooth OBEX service (bluez-obexd).";
    }
    return message;
  }
  const char* path = nullptr;
  g_variant_get(reply, "(&o)", &path);
  const std::string session_path = path != nullptr ? path : "";
  g_variant_unref(reply);
  if (session != nullptr) {
    *session = session_path;
  }
  reply = g_dbus_connection_call_sync(bus, kObex, session_path.c_str(), "org.bluez.obex.ObjectPush1", "SendFile",
                                      g_variant_new("(s)", file.c_str()), G_VARIANT_TYPE("(oa{sv})"),
                                      G_DBUS_CALL_FLAGS_NONE, 30000, nullptr, &gerror);
  std::string error;
  if (reply == nullptr) {
    error = take_error(gerror, "The device did not accept the file.");
  } else {
    const char* transfer_path = nullptr;
    g_variant_get(reply, "(&o@a{sv})", &transfer_path, nullptr);
    if (transfer != nullptr && transfer_path != nullptr) {
      *transfer = transfer_path;
    }
    g_variant_unref(reply);
  }
  g_object_unref(bus);
  if (!error.empty()) {
    end_session(session_path);
  }
  return error;
}

std::string BluezClient::transfer_status(const std::string& transfer, unsigned long long* sent,
                                         unsigned long long* size) const {
  if (settings_sample()) {
    return "complete";
  }
  GDBusConnection* bus = session_bus();
  if (bus == nullptr) {
    return "error";
  }
  GVariant* reply = g_dbus_connection_call_sync(bus, kObex, transfer.c_str(), "org.freedesktop.DBus.Properties",
                                                "GetAll", g_variant_new("(s)", "org.bluez.obex.Transfer1"),
                                                G_VARIANT_TYPE("(a{sv})"), G_DBUS_CALL_FLAGS_NONE, 3000, nullptr,
                                                nullptr);
  g_object_unref(bus);
  if (reply == nullptr) {
    // obexd removes a transfer object once it ends, either way.
    return "gone";
  }
  GVariant* props = g_variant_get_child_value(reply, 0);
  const std::string status = variant_string(props, "Status");
  if (GVariant* value = g_variant_lookup_value(props, "Transferred", G_VARIANT_TYPE_UINT64)) {
    if (sent != nullptr) {
      *sent = g_variant_get_uint64(value);
    }
    g_variant_unref(value);
  }
  if (GVariant* value = g_variant_lookup_value(props, "Size", G_VARIANT_TYPE_UINT64)) {
    if (size != nullptr) {
      *size = g_variant_get_uint64(value);
    }
    g_variant_unref(value);
  }
  g_variant_unref(props);
  g_variant_unref(reply);
  return status.empty() ? "queued" : status;
}

void BluezClient::end_session(const std::string& session) {
  if (session.empty() || settings_sample()) {
    return;
  }
  GDBusConnection* bus = session_bus();
  if (bus == nullptr) {
    return;
  }
  GVariant* reply = g_dbus_connection_call_sync(bus, kObex, "/org/bluez/obex", "org.bluez.obex.Client1",
                                                "RemoveSession", g_variant_new("(o)", session.c_str()), nullptr,
                                                G_DBUS_CALL_FLAGS_NONE, 3000, nullptr, nullptr);
  if (reply != nullptr) {
    g_variant_unref(reply);
  }
  g_object_unref(bus);
}

void BluezClient::connect_device_async(const std::string& device, Done done) {
  if (settings_sample()) {
    Glib_idle(std::move(done));
    return;
  }
  // Headsets often take 5 to 15 s to bring up their audio profile.
  call_async(G_BUS_TYPE_SYSTEM, kService, device, kDevice, "Connect", nullptr, nullptr, 25000,
             "The device did not connect.",
             [done = std::move(done)](GVariant*, const std::string& error) { if (done) done(error); });
}

void BluezClient::disconnect_device_async(const std::string& device, Done done) {
  if (settings_sample()) {
    Glib_idle(std::move(done));
    return;
  }
  call_async(G_BUS_TYPE_SYSTEM, kService, device, kDevice, "Disconnect", nullptr, nullptr, 10000,
             "The device did not disconnect.",
             [done = std::move(done)](GVariant*, const std::string& error) { if (done) done(error); });
}

void BluezClient::remove_device_async(const std::string& adapter, const std::string& device, Done done) {
  if (adapter.empty()) {
    if (done) {
      done("No Bluetooth adapter is available.");
    }
    return;
  }
  if (settings_sample()) {
    Glib_idle(std::move(done));
    return;
  }
  call_async(G_BUS_TYPE_SYSTEM, kService, adapter, kAdapter, "RemoveDevice", g_variant_new("(o)", device.c_str()),
             nullptr, 10000, "The device was not removed.",
             [done = std::move(done)](GVariant*, const std::string& error) { if (done) done(error); });
}

void BluezClient::send_file_async(const std::string& address, const std::string& file, SendDone done) {
  if (settings_sample()) {
    if (done) {
      done({}, "sample", {});
    }
    return;
  }
  GVariantBuilder args;
  g_variant_builder_init(&args, G_VARIANT_TYPE("a{sv}"));
  g_variant_builder_add(&args, "{sv}", "Target", g_variant_new_string("opp"));
  // CreateSession opens a real link: an asleep or distant device takes the
  // whole timeout, which now only keeps the row busy.
  call_async(G_BUS_TYPE_SESSION, kObex, "/org/bluez/obex", "org.bluez.obex.Client1", "CreateSession",
             g_variant_new("(sa{sv})", address.c_str(), &args), G_VARIANT_TYPE("(o)"), 30000,
             "Could not reach the device.",
             [file, done = std::move(done)](GVariant* reply, const std::string& error) mutable {
               if (reply == nullptr) {
                 std::string text = error;
                 if (text.find("off or not available") != std::string::npos) {
                   text = "Sending files needs the Bluetooth file service (bluez-obexd).";
                 }
                 if (done) {
                   done(text, {}, {});
                 }
                 return;
               }
               const char* path = nullptr;
               g_variant_get(reply, "(&o)", &path);
               const std::string session = path != nullptr ? path : "";
               call_async(G_BUS_TYPE_SESSION, kObex, session, "org.bluez.obex.ObjectPush1", "SendFile",
                          g_variant_new("(s)", file.c_str()), G_VARIANT_TYPE("(oa{sv})"), 30000,
                          "The device did not accept the file.",
                          [session, done = std::move(done)](GVariant* sent, const std::string& failed) {
                            std::string transfer;
                            if (sent != nullptr) {
                              const char* transfer_path = nullptr;
                              g_variant_get(sent, "(&o@a{sv})", &transfer_path, nullptr);
                              transfer = transfer_path != nullptr ? transfer_path : "";
                            } else {
                              BluezClient().end_session(session);
                            }
                            if (done) {
                              done(failed, transfer, sent != nullptr ? session : std::string());
                            }
                          });
             });
}

void BluezClient::transfer_status_async(const std::string& transfer, StatusDone done) {
  if (settings_sample()) {
    if (done) {
      done("complete", 0, 0);
    }
    return;
  }
  call_async(G_BUS_TYPE_SESSION, kObex, transfer, "org.freedesktop.DBus.Properties", "GetAll",
             g_variant_new("(s)", "org.bluez.obex.Transfer1"), G_VARIANT_TYPE("(a{sv})"), 5000, "",
             [done = std::move(done)](GVariant* reply, const std::string&) {
               if (!done) {
                 return;
               }
               if (reply == nullptr) {
                 done("gone", 0, 0);  // obexd drops a transfer once it ends
                 return;
               }
               GVariant* props = g_variant_get_child_value(reply, 0);
               const std::string status = variant_string(props, "Status");
               unsigned long long sent = 0;
               unsigned long long size = 0;
               if (GVariant* value = g_variant_lookup_value(props, "Transferred", G_VARIANT_TYPE_UINT64)) {
                 sent = g_variant_get_uint64(value);
                 g_variant_unref(value);
               }
               if (GVariant* value = g_variant_lookup_value(props, "Size", G_VARIANT_TYPE_UINT64)) {
                 size = g_variant_get_uint64(value);
                 g_variant_unref(value);
               }
               g_variant_unref(props);
               done(status.empty() ? "queued" : status, sent, size);
             });
}

bool bluetooth_agent_running() {
  GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
  if (bus == nullptr) {
    return false;
  }
  GVariant* reply = g_dbus_connection_call_sync(
      bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "NameHasOwner",
      g_variant_new("(s)", "org.lunduke.LcosSettings.BluetoothAgent"), G_VARIANT_TYPE("(b)"),
      G_DBUS_CALL_FLAGS_NONE, 1500, nullptr, nullptr);
  g_object_unref(bus);
  if (reply == nullptr) {
    return false;
  }
  gboolean owned = FALSE;
  g_variant_get(reply, "(b)", &owned);
  g_variant_unref(reply);
  return owned != FALSE;
}

}  // namespace lcos
