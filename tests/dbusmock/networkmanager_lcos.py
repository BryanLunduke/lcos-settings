# SPDX-License-Identifier: GPL-3.0-or-later
"""python-dbusmock's NetworkManager template with two gaps filled for the
Command Center tests:

* Settings.Connection.Update2, which libnm 1.12+ uses for commit_changes;
  the stock template only has Update.
* AddAndActivateConnection with full settings. The stock version rebuilds
  the connection from a small table of security enums and throws on WPA2
  CCMP flags; here the caller's settings are saved as given.

Everything else is the stock template.
"""
# pylint: disable=wildcard-import,unused-wildcard-import,invalid-name
import time

import dbus
import dbusmock
from dbusmock.templates import networkmanager as base
from dbusmock.templates.networkmanager import *  # noqa: F401,F403

BUS_NAME = base.BUS_NAME
MAIN_OBJ = base.MAIN_OBJ
SYSTEM_BUS = base.SYSTEM_BUS
IS_OBJECT_MANAGER = base.IS_OBJECT_MANAGER


def _add_update2(path):
    obj = dbusmock.get_object(path)
    if "Update2" not in obj.methods.get(base.CSETTINGS_IFACE, {}):
        obj.AddMethod(base.CSETTINGS_IFACE, "Update2", "a{sa{sv}}ua{sv}", "a{sv}",
                      "self.ConnectionUpdate(self, args[0]); ret = dbus.Dictionary({}, signature='sv')")


@dbus.service.method(base.SETTINGS_IFACE, in_signature="a{sa{sv}}", out_signature="o")
def SettingsAddConnection(self, connection_settings):
    path = base.SettingsAddConnection(self, connection_settings)
    _add_update2(path)
    return path


def _add_and_activate(self, conn_conf, dev, ap):
    # Tests can slow this down to model a polkit prompt or a busy daemon.
    delay = float(getattr(self, "lcos_delay", 0))
    if delay > 0:
        time.sleep(delay)
    settings_obj = dbusmock.get_object(base.SETTINGS_OBJ)
    connection = dbus.ObjectPath(settings_obj.SettingsAddConnection(conn_conf))
    active = base.activate_connection(self, connection, dev, ap)
    return (connection, active)


def load(mock, parameters):
    base.load(mock, parameters)
    manager = dbusmock.get_object(base.MANAGER_OBJ)
    manager.add_and_activate_connection = _add_and_activate
    manager.AddMethod("org.freedesktop.DBus.Mock", "SetAddAndActivateDelay", "d", "",
                      "self.lcos_delay = args[0]")
