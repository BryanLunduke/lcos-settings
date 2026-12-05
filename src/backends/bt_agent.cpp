// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/bt_agent.hpp"

#include "logic/bluetooth_model.hpp"

#include <glib/gstdio.h>

#include <cstring>

namespace lcos {
namespace {

const char kAgentXml[] =
    "<node>"
    " <interface name='org.bluez.Agent1'>"
    "  <method name='Release'/>"
    "  <method name='RequestPinCode'><arg type='o' direction='in'/><arg type='s' direction='out'/></method>"
    "  <method name='DisplayPinCode'><arg type='o' direction='in'/><arg type='s' direction='in'/></method>"
    "  <method name='RequestPasskey'><arg type='o' direction='in'/><arg type='u' direction='out'/></method>"
    "  <method name='DisplayPasskey'><arg type='o' direction='in'/><arg type='u' direction='in'/>"
    "   <arg type='q' direction='in'/></method>"
    "  <method name='RequestConfirmation'><arg type='o' direction='in'/><arg type='u' direction='in'/></method>"
    "  <method name='RequestAuthorization'><arg type='o' direction='in'/></method>"
    "  <method name='AuthorizeService'><arg type='o' direction='in'/><arg type='s' direction='in'/></method>"
    "  <method name='Cancel'/>"
    " </interface>"
    "</node>";

const char kObexAgentXml[] =
    "<node>"
    " <interface name='org.bluez.obex.Agent1'>"
    "  <method name='Release'/>"
    "  <method name='AuthorizePush'><arg type='o' direction='in'/><arg type='s' direction='out'/></method>"
    "  <method name='Cancel'/>"
    " </interface>"
    "</node>";

constexpr const char* kRejected = "org.bluez.Error.Rejected";
constexpr const char* kCanceled = "org.bluez.Error.Canceled";
constexpr const char* kObexRejected = "org.bluez.obex.Error.Rejected";
constexpr const char* kObexCanceled = "org.bluez.obex.Error.Canceled";

struct Guarded {
  BluetoothAgent* agent;
  std::weak_ptr<bool> alive;
};

void agent_call(GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar* method, GVariant* params,
                GDBusMethodInvocation* invocation, gpointer user) {
  static_cast<BluetoothAgent*>(user)->handle_agent(invocation, method, params);
}

void obex_call(GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar* method, GVariant* params,
               GDBusMethodInvocation* invocation, gpointer user) {
  static_cast<BluetoothAgent*>(user)->handle_obex(invocation, method, params);
}

const GDBusInterfaceVTable kAgentVTable = {agent_call, nullptr, nullptr, {nullptr}};
const GDBusInterfaceVTable kObexVTable = {obex_call, nullptr, nullptr, {nullptr}};

std::string lookup_string(GVariant* props, const char* key) {
  GVariant* value = g_variant_lookup_value(props, key, G_VARIANT_TYPE_STRING);
  std::string out;
  if (value != nullptr) {
    out = g_variant_get_string(value, nullptr);
    g_variant_unref(value);
  }
  return out;
}

GVariant* get_all(GDBusConnection* bus, const char* service, const std::string& path, const char* iface) {
  if (bus == nullptr || path.empty()) {
    return nullptr;
  }
  GVariant* reply = g_dbus_connection_call_sync(bus, service, path.c_str(), "org.freedesktop.DBus.Properties",
                                                "GetAll", g_variant_new("(s)", iface), G_VARIANT_TYPE("(a{sv})"),
                                                G_DBUS_CALL_FLAGS_NONE, 2000, nullptr, nullptr);
  if (reply == nullptr) {
    return nullptr;
  }
  GVariant* props = g_variant_get_child_value(reply, 0);
  g_variant_unref(reply);
  return props;
}

std::string size_text(guint64 size) {
  if (size >= 1024ull * 1024ull) {
    return std::to_string((size + 512ull * 1024ull) / (1024ull * 1024ull)) + " MB";
  }
  if (size >= 1024ull) {
    return std::to_string((size + 512ull) / 1024ull) + " KB";
  }
  return std::to_string(size) + " bytes";
}

}  // namespace

BluetoothAgent::BluetoothAgent(std::unique_ptr<BtPrompter> prompter, std::string receive_dir)
    : prompter_(std::move(prompter)), receive_dir_(std::move(receive_dir)), alive_(std::make_shared<bool>(true)) {}

BluetoothAgent::~BluetoothAgent() {
  cancel_all(nullptr);
  if (bluez_watch_ != 0) {
    g_bus_unwatch_name(bluez_watch_);
  }
  if (obex_watch_ != 0) {
    g_bus_unwatch_name(obex_watch_);
  }
  if (system_ != nullptr) {
    if (registered_) {
      GVariant* reply = g_dbus_connection_call_sync(system_, "org.bluez", "/org/bluez", "org.bluez.AgentManager1",
                                                    "UnregisterAgent", g_variant_new("(o)", kAgentPath), nullptr,
                                                    G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, nullptr);
      if (reply != nullptr) {
        g_variant_unref(reply);
      }
    }
    if (agent_id_ != 0) {
      g_dbus_connection_unregister_object(system_, agent_id_);
    }
    g_object_unref(system_);
  }
  if (session_ != nullptr) {
    if (obex_registered_) {
      GVariant* reply = g_dbus_connection_call_sync(session_, "org.bluez.obex", "/org/bluez/obex",
                                                    "org.bluez.obex.AgentManager1", "UnregisterAgent",
                                                    g_variant_new("(o)", kObexAgentPath), nullptr,
                                                    G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, nullptr);
      if (reply != nullptr) {
        g_variant_unref(reply);
      }
    }
    if (obex_id_ != 0) {
      g_dbus_connection_unregister_object(session_, obex_id_);
    }
    g_object_unref(session_);
  }
}

bool BluetoothAgent::start(std::string* error) {
  GError* gerror = nullptr;
  system_ = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, &gerror);
  if (system_ == nullptr) {
    if (error != nullptr) {
      *error = gerror != nullptr ? gerror->message : "The system bus is not available.";
    }
    g_clear_error(&gerror);
    return false;
  }
  GDBusNodeInfo* node = g_dbus_node_info_new_for_xml(kAgentXml, nullptr);
  agent_id_ = g_dbus_connection_register_object(system_, kAgentPath, node->interfaces[0], &kAgentVTable, this,
                                                nullptr, &gerror);
  g_dbus_node_info_unref(node);
  if (agent_id_ == 0) {
    if (error != nullptr) {
      *error = gerror != nullptr ? gerror->message : "Could not export the Bluetooth agent.";
    }
    g_clear_error(&gerror);
    return false;
  }
  bluez_watch_ = g_bus_watch_name_on_connection(
      system_, "org.bluez", G_BUS_NAME_WATCHER_FLAGS_NONE,
      [](GDBusConnection*, const gchar*, const gchar*, gpointer user) {
        static_cast<BluetoothAgent*>(user)->bluez_appeared();
      },
      [](GDBusConnection*, const gchar*, gpointer user) { static_cast<BluetoothAgent*>(user)->bluez_vanished(); },
      this, nullptr);

  session_ = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
  if (session_ != nullptr) {
    GDBusNodeInfo* obex = g_dbus_node_info_new_for_xml(kObexAgentXml, nullptr);
    obex_id_ = g_dbus_connection_register_object(session_, kObexAgentPath, obex->interfaces[0], &kObexVTable, this,
                                                 nullptr, nullptr);
    g_dbus_node_info_unref(obex);
    obex_watch_ = g_bus_watch_name_on_connection(
        session_, "org.bluez.obex", G_BUS_NAME_WATCHER_FLAGS_NONE,
        [](GDBusConnection*, const gchar*, const gchar*, gpointer user) {
          static_cast<BluetoothAgent*>(user)->obex_appeared();
        },
        [](GDBusConnection*, const gchar*, gpointer user) { static_cast<BluetoothAgent*>(user)->obex_vanished(); },
        this, nullptr);
  }
  return true;
}

void BluetoothAgent::register_agent() {
  auto* guard = new Guarded{this, alive_};
  g_dbus_connection_call(
      system_, "org.bluez", "/org/bluez", "org.bluez.AgentManager1", "RegisterAgent",
      g_variant_new("(os)", kAgentPath, kCapability), nullptr, G_DBUS_CALL_FLAGS_NONE, 5000, nullptr,
      [](GObject* source, GAsyncResult* result, gpointer user) {
        std::unique_ptr<Guarded> guard(static_cast<Guarded*>(user));
        GError* gerror = nullptr;
        GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &gerror);
        const bool exists = gerror != nullptr && gerror->message != nullptr &&
                            std::strstr(gerror->message, "AlreadyExists") != nullptr;
        if (guard->alive.expired()) {
          g_clear_error(&gerror);
          if (reply != nullptr) {
            g_variant_unref(reply);
          }
          return;
        }
        BluetoothAgent* agent = guard->agent;
        if (reply == nullptr && !exists) {
          agent->last_error_ = gerror != nullptr ? gerror->message : "RegisterAgent failed";
          g_clear_error(&gerror);
          return;
        }
        g_clear_error(&gerror);
        if (reply != nullptr) {
          g_variant_unref(reply);
        }
        auto* again = new Guarded{agent, agent->alive_};
        g_dbus_connection_call(
            agent->system_, "org.bluez", "/org/bluez", "org.bluez.AgentManager1", "RequestDefaultAgent",
            g_variant_new("(o)", kAgentPath), nullptr, G_DBUS_CALL_FLAGS_NONE, 5000, nullptr,
            [](GObject* source2, GAsyncResult* result2, gpointer user2) {
              std::unique_ptr<Guarded> second(static_cast<Guarded*>(user2));
              GError* failed = nullptr;
              GVariant* done = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source2), result2, &failed);
              if (!second->alive.expired()) {
                if (done != nullptr) {
                  second->agent->registered_ = true;
                } else {
                  second->agent->last_error_ = failed != nullptr ? failed->message : "RequestDefaultAgent failed";
                }
              }
              g_clear_error(&failed);
              if (done != nullptr) {
                g_variant_unref(done);
              }
            },
            again);
      },
      guard);
}

void BluetoothAgent::register_obex() {
  auto* guard = new Guarded{this, alive_};
  g_dbus_connection_call(
      session_, "org.bluez.obex", "/org/bluez/obex", "org.bluez.obex.AgentManager1", "RegisterAgent",
      g_variant_new("(o)", kObexAgentPath), nullptr, G_DBUS_CALL_FLAGS_NONE, 5000, nullptr,
      [](GObject* source, GAsyncResult* result, gpointer user) {
        std::unique_ptr<Guarded> guard(static_cast<Guarded*>(user));
        GError* gerror = nullptr;
        GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &gerror);
        if (!guard->alive.expired()) {
          if (reply != nullptr || (gerror != nullptr && std::strstr(gerror->message, "AlreadyExists") != nullptr)) {
            guard->agent->obex_registered_ = true;
          } else {
            guard->agent->last_error_ = gerror != nullptr ? gerror->message : "obex RegisterAgent failed";
          }
        }
        g_clear_error(&gerror);
        if (reply != nullptr) {
          g_variant_unref(reply);
        }
      },
      guard);
}

void BluetoothAgent::bluez_appeared() { register_agent(); }

void BluetoothAgent::bluez_vanished() {
  registered_ = false;
  cancel_all(kCanceled);
}

void BluetoothAgent::obex_appeared() { register_obex(); }

void BluetoothAgent::obex_vanished() { obex_registered_ = false; }

int BluetoothAgent::remember(GDBusMethodInvocation* invocation) {
  const int id = next_id_++;
  pending_[id] = invocation;
  return id;
}

GDBusMethodInvocation* BluetoothAgent::take(int id) {
  auto found = pending_.find(id);
  if (found == pending_.end()) {
    return nullptr;
  }
  GDBusMethodInvocation* invocation = found->second;
  pending_.erase(found);
  return invocation;
}

void BluetoothAgent::cancel_all(const char* error_name) {
  auto pending = pending_;
  pending_.clear();
  for (const auto& item : pending) {
    if (prompter_) {
      prompter_->close(item.first);
    }
    if (error_name != nullptr) {
      g_dbus_method_invocation_return_dbus_error(item.second, error_name, "Canceled");
    } else {
      g_object_unref(item.second);
    }
  }
}

std::string BluetoothAgent::device_name(const std::string& path) {
  GVariant* props = get_all(system_, "org.bluez", path, "org.bluez.Device1");
  std::string name;
  if (props != nullptr) {
    name = lookup_string(props, "Alias");
    if (name.empty()) {
      name = lookup_string(props, "Address");
    }
    g_variant_unref(props);
  }
  return name.empty() ? std::string("A Bluetooth device") : name;
}

void BluetoothAgent::handle_agent(GDBusMethodInvocation* invocation, const char* method, GVariant* params) {
  std::weak_ptr<bool> alive = alive_;
  const std::string name = method != nullptr ? method : "";
  if (name == "Release") {
    registered_ = false;
    cancel_all(kCanceled);
    g_dbus_method_invocation_return_value(invocation, nullptr);
    return;
  }
  if (name == "Cancel") {
    cancel_all(kCanceled);
    g_dbus_method_invocation_return_value(invocation, nullptr);
    return;
  }
  const char* device = nullptr;
  g_variant_get_child(params, 0, "&o", &device);
  const std::string device_label = device_name(device != nullptr ? device : "");
  if (name == "DisplayPinCode" || name == "DisplayPasskey") {
    std::string code;
    if (name == "DisplayPinCode") {
      const char* pin = nullptr;
      g_variant_get_child(params, 1, "&s", &pin);
      code = pin != nullptr ? pin : "";
    } else {
      guint32 passkey = 0;
      g_variant_get_child(params, 1, "u", &passkey);
      code = bluetooth_passkey_text(passkey);
    }
    prompter_->show_code(0, device_label, code);
    g_dbus_method_invocation_return_value(invocation, nullptr);
    return;
  }
  const int id = remember(invocation);
  if (name == "RequestPinCode") {
    prompter_->ask_pin(id, device_label, [this, id, alive](bool ok, std::string pin) {
      if (alive.expired()) {
        return;
      }
      GDBusMethodInvocation* call = take(id);
      if (call == nullptr) {
        return;
      }
      if (ok && bluetooth_pin_ok(pin)) {
        g_dbus_method_invocation_return_value(call, g_variant_new("(s)", pin.c_str()));
      } else {
        g_dbus_method_invocation_return_dbus_error(call, kRejected, "Rejected");
      }
    });
  } else if (name == "RequestPasskey") {
    prompter_->ask_passkey(id, device_label, [this, id, alive](bool ok, unsigned passkey) {
      if (alive.expired()) {
        return;
      }
      GDBusMethodInvocation* call = take(id);
      if (call == nullptr) {
        return;
      }
      if (ok && passkey <= 999999) {
        g_dbus_method_invocation_return_value(call, g_variant_new("(u)", passkey));
      } else {
        g_dbus_method_invocation_return_dbus_error(call, kRejected, "Rejected");
      }
    });
  } else if (name == "RequestConfirmation") {
    guint32 passkey = 0;
    g_variant_get_child(params, 1, "u", &passkey);
    prompter_->ask_confirm_code(id, device_label, bluetooth_passkey_text(passkey), [this, id, alive](bool ok) {
      if (alive.expired()) {
        return;
      }
      GDBusMethodInvocation* call = take(id);
      if (call == nullptr) {
        return;
      }
      if (ok) {
        g_dbus_method_invocation_return_value(call, nullptr);
      } else {
        g_dbus_method_invocation_return_dbus_error(call, kRejected, "Rejected");
      }
    });
  } else {
    std::string title = "Bluetooth";
    std::string question;
    if (name == "RequestConfirmation") {
      guint32 passkey = 0;
      g_variant_get_child(params, 1, "u", &passkey);
      title = "Pair with " + device_label + "?";
      question = "Does " + device_label + " show the code " + bluetooth_passkey_text(passkey) + "?";
    } else if (name == "RequestAuthorization") {
      title = "Pair with " + device_label + "?";
      question = device_label + " wants to pair with this computer.";
    } else if (name == "AuthorizeService") {
      const char* uuid = nullptr;
      g_variant_get_child(params, 1, "&s", &uuid);
      title = "Allow " + device_label + "?";
      question = device_label + " wants to use " + bluetooth_service_name(uuid != nullptr ? uuid : "") + ".";
    } else {
      take(id);
      g_dbus_method_invocation_return_dbus_error(invocation, "org.freedesktop.DBus.Error.UnknownMethod", method);
      return;
    }
    prompter_->ask_yes_no(id, title, question, [this, id, alive](bool ok) {
      if (alive.expired()) {
        return;
      }
      GDBusMethodInvocation* call = take(id);
      if (call == nullptr) {
        return;
      }
      if (ok) {
        g_dbus_method_invocation_return_value(call, nullptr);
      } else {
        g_dbus_method_invocation_return_dbus_error(call, kRejected, "Rejected");
      }
    });
  }
}

void BluetoothAgent::handle_obex(GDBusMethodInvocation* invocation, const char* method, GVariant* params) {
  std::weak_ptr<bool> alive = alive_;
  const std::string name = method != nullptr ? method : "";
  if (name == "Release") {
    obex_registered_ = false;
    g_dbus_method_invocation_return_value(invocation, nullptr);
    return;
  }
  if (name == "Cancel") {
    auto pending = pending_;
    for (const auto& item : pending) {
      if (g_strcmp0(g_dbus_method_invocation_get_interface_name(item.second), "org.bluez.obex.Agent1") == 0) {
        pending_.erase(item.first);
        prompter_->close(item.first);
        g_dbus_method_invocation_return_dbus_error(item.second, kObexCanceled, "Canceled");
      }
    }
    g_dbus_method_invocation_return_value(invocation, nullptr);
    return;
  }
  if (name != "AuthorizePush") {
    g_dbus_method_invocation_return_dbus_error(invocation, "org.freedesktop.DBus.Error.UnknownMethod", method);
    return;
  }
  const char* transfer = nullptr;
  g_variant_get_child(params, 0, "&o", &transfer);
  std::string file = "a file";
  guint64 size = 0;
  std::string sender = "A Bluetooth device";
  if (GVariant* props = get_all(session_, "org.bluez.obex", transfer != nullptr ? transfer : "",
                                "org.bluez.obex.Transfer1")) {
    const std::string offered = lookup_string(props, "Name");
    if (!offered.empty()) {
      file = offered;
    }
    if (GVariant* value = g_variant_lookup_value(props, "Size", G_VARIANT_TYPE_UINT64)) {
      size = g_variant_get_uint64(value);
      g_variant_unref(value);
    }
    GVariant* session_value = g_variant_lookup_value(props, "Session", G_VARIANT_TYPE_OBJECT_PATH);
    if (session_value != nullptr) {
      const std::string session_path = g_variant_get_string(session_value, nullptr);
      g_variant_unref(session_value);
      if (GVariant* session = get_all(session_, "org.bluez.obex", session_path, "org.bluez.obex.Session1")) {
        const std::string address = lookup_string(session, "Destination");
        if (!address.empty()) {
          sender = address;
        }
        g_variant_unref(session);
      }
    }
    g_variant_unref(props);
  }
  const int id = remember(invocation);
  const std::string offered_name = file;
  std::string question = sender + " wants to send you “" + file + "”";
  if (size > 0) {
    question += " (" + size_text(size) + ")";
  }
  question += ". It will be saved in " + receive_dir_ + ".";
  prompter_->ask_yes_no(id, "Accept a file?", question, [this, id, alive, offered_name](bool ok) {
    if (alive.expired()) {
      return;
    }
    GDBusMethodInvocation* call = take(id);
    if (call == nullptr) {
      return;
    }
    if (!ok) {
      g_dbus_method_invocation_return_dbus_error(call, kObexRejected, "Rejected");
      return;
    }
    g_mkdir_with_parents(receive_dir_.c_str(), 0700);
    const std::string path = bluetooth_receive_path(receive_dir_, offered_name);
    g_dbus_method_invocation_return_value(call, g_variant_new("(s)", path.c_str()));
  });
}

}  // namespace lcos
