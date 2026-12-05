# SPDX-License-Identifier: GPL-3.0-or-later
"""obexd mock for Command Center's service tests.

python-dbusmock's stock bluez5-obex template only knows PBAP sessions and
registers agents with the wrong signature. This one has what Command Center
uses: AgentManager1.RegisterAgent(o), Client1.CreateSession with the OPP
target, ObjectPush1.SendFile, Transfer1 objects, and a Mock method that makes
an incoming push ask the registered agent (AuthorizePush), like obexd does.
"""

import os

import dbus

from dbusmock import OBJECT_MANAGER_IFACE, mockobject

BUS_NAME = "org.bluez.obex"
MAIN_OBJ = "/"
SYSTEM_BUS = False
IS_OBJECT_MANAGER = True

MOCK_IFACE = "org.bluez.obex.Mock"
AGENT_MANAGER_IFACE = "org.bluez.obex.AgentManager1"
CLIENT_IFACE = "org.bluez.obex.Client1"
SESSION_IFACE = "org.bluez.obex.Session1"
PUSH_IFACE = "org.bluez.obex.ObjectPush1"
TRANSFER_IFACE = "org.bluez.obex.Transfer1"

state = {"agent": None, "sessions": 0, "transfers": 0, "push": ("none", "")}


def load(mock, _parameters):
    mock.AddObject(
        "/org/bluez/obex",
        AGENT_MANAGER_IFACE,
        {},
        [
            ("RegisterAgent", "o", "", RegisterAgent),
            ("UnregisterAgent", "o", "", UnregisterAgent),
        ],
    )
    obex = mockobject.objects["/org/bluez/obex"]
    obex.AddMethods(
        CLIENT_IFACE,
        [
            ("CreateSession", "sa{sv}", "o", CreateSession),
            ("RemoveSession", "o", "", RemoveSession),
        ],
    )


@dbus.service.method(AGENT_MANAGER_IFACE, in_signature="o", out_signature="")
def RegisterAgent(_self, path):
    if state["agent"] is not None:
        raise dbus.exceptions.DBusException("Agent already registered", name="org.bluez.obex.Error.AlreadyExists")
    state["agent"] = str(path)


@dbus.service.method(AGENT_MANAGER_IFACE, in_signature="o", out_signature="")
def UnregisterAgent(_self, path):
    if state["agent"] != str(path):
        raise dbus.exceptions.DBusException("Agent not registered", name="org.bluez.obex.Error.DoesNotExist")
    state["agent"] = None


@dbus.service.method(CLIENT_IFACE, in_signature="sa{sv}", out_signature="o")
def CreateSession(self, destination, args):
    if str(args.get("Target", "")).lower() != "opp":
        raise dbus.exceptions.DBusException("Only OPP is mocked", name="org.bluez.obex.Error.NotSupported")
    state["sessions"] += 1
    path = f"/org/bluez/obex/client/session{state['sessions']}"
    self.AddObject(
        path,
        SESSION_IFACE,
        {
            "Source": dbus.String("00:01:02:03:04:05"),
            "Destination": dbus.String(destination),
            "Target": dbus.String("00001105-0000-1000-8000-00805f9b34fb"),
        },
        [],
    )
    mockobject.objects[path].AddMethods(PUSH_IFACE, [("SendFile", "s", "oa{sv}", SendFile)])
    return dbus.ObjectPath(path)


@dbus.service.method(CLIENT_IFACE, in_signature="o", out_signature="")
def RemoveSession(self, path):
    if str(path) not in mockobject.objects:
        raise dbus.exceptions.DBusException("No such session", name="org.bluez.obex.Error.DoesNotExist")
    self.RemoveObject(path)


def add_transfer(session, name, size, status, filename):
    state["transfers"] += 1
    path = f"{session}/transfer{state['transfers']}"
    props = {
        "Status": dbus.String(status),
        "Name": dbus.String(name),
        "Size": dbus.UInt64(size),
        "Transferred": dbus.UInt64(size if status == "complete" else 0),
        "Filename": dbus.String(filename),
        "Session": dbus.ObjectPath(session),
    }
    mockobject.objects["/"].AddObject(path, TRANSFER_IFACE, props, [])
    return path, props


@dbus.service.method(PUSH_IFACE, in_signature="s", out_signature="oa{sv}")
def SendFile(self, source):
    if not os.path.isfile(source):
        raise dbus.exceptions.DBusException("No such file", name="org.bluez.obex.Error.InvalidArguments")
    path, props = add_transfer(self.path, os.path.basename(source), os.path.getsize(source), "complete", source)
    return (dbus.ObjectPath(path), dbus.Dictionary(props, signature="sv"))


@dbus.service.method(MOCK_IFACE, in_signature="sts", out_signature="s")
def IncomingPush(self, name, size, agent_bus):
    """Asks the agent like obexd does. Read the answer with LastPush.

    dbusmock does not hand template methods the caller's bus name, so the
    test passes the agent's unique name in agent_bus.
    """
    if state["agent"] is None:
        raise dbus.exceptions.DBusException("No agent", name="org.bluez.obex.Error.NoAgent")
    if "/org/bluez/obex/server/session1" not in mockobject.objects:
        self.AddObject("/org/bluez/obex/server/session1", SESSION_IFACE, {"Target": dbus.String("opp")}, [])
    path, _ = add_transfer("/org/bluez/obex/server/session1", name, size, "queued", "")
    state["push"] = ("waiting", "")
    agent = dbus.SessionBus().get_object(agent_bus, state["agent"])

    def ok(filename):
        state["push"] = ("accepted", str(filename))

    def failed(error):
        state["push"] = ("rejected", error.get_dbus_name())

    agent.AuthorizePush(
        dbus.ObjectPath(path), dbus_interface="org.bluez.obex.Agent1", reply_handler=ok, error_handler=failed
    )
    return path


@dbus.service.method(MOCK_IFACE, in_signature="", out_signature="ss")
def LastPush(_self):
    return state["push"]


@dbus.service.method(MOCK_IFACE, in_signature="", out_signature="s")
def AgentPath(_self):
    return state["agent"] or ""
