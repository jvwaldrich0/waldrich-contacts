#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The service from outside, with the real clock, on a bus and in a folder of its own.
It makes no sound and shows nothing. Needs python-gobject.
usage: service.py path/to/waldrich-contactsd"""
import atexit, json, os, pathlib, random, shutil, signal, sqlite3, subprocess, sys, tempfile, time

daemon, app = os.path.abspath(sys.argv[1]), "lu.waldrich.Contacts"
if "WALDRICH_CONTACTS_HOME" not in os.environ:
    # nothing of the person's session goes in: neither its bus, nor its keyring, nor its systemd
    home = tempfile.mkdtemp(prefix="waldrich-contacts-")
    clean = {"PATH": os.environ["PATH"], "HOME": home, "XDG_DATA_HOME": home + "/data", "XDG_CONFIG_HOME": home + "/config", "XDG_DATA_DIRS": home, "XDG_RUNTIME_DIR": home,
             "QT_FORCE_STDERR_LOGGING": "1", "WALDRICH_CONTACTS_HOME": home, "LC_ALL": os.environ.get("LC_ALL", "C.UTF-8"), **({"TZ": os.environ["TZ"]} if "TZ" in os.environ else {})}
    # a bus that starts no other program
    pathlib.Path(home, "bus.conf").write_text(f'''<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN" "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig><type>session</type><listen>unix:dir={home}</listen><policy context="default"><allow send_destination="*" eavesdrop="true"/><allow eavesdrop="true"/><allow own="*"/></policy></busconfig>''')
    code = subprocess.run(["dbus-run-session", f"--config-file={home}/bus.conf", "--", sys.executable, *sys.argv], env=clean).returncode
    shutil.rmtree(home)
    sys.exit(code)

from gi.repository import Gio, GLib  # noqa: E402

home = pathlib.Path(os.environ["WALDRICH_CONTACTS_HOME"])
kept = home / "data/waldrich-contacts/contacts.db"
log = open(home / "log", "w+")
bus = Gio.bus_get_sync(Gio.BusType.SESSION)
loop = GLib.MainContext.default()


class Window:
    """What is asked to show itself."""
    def __init__(self):
        self.asked = []
        xml = f'<node><interface name="{app}.Window"><method name="Show"><arg type="x" direction="in"/></method></interface></node>'
        bus.register_object("/Window", Gio.DBusNodeInfo.new_for_xml(xml).interfaces[0], self.called)
        Gio.bus_own_name_on_connection(bus, app + ".Window", 0, None, None)

    def called(self, _bus, _from, _path, _interface, _method, args, call):
        self.asked.append(args.unpack())
        call.return_value(None)


def wait(until, seconds=5, what=""):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        while loop.iteration(False):
            pass
        if until():
            return
        time.sleep(0.01)
    raise AssertionError(what or "waited in vain")


def call(method, signature="", *args):
    done = {}

    def answered(source, result):
        try:
            done["ok"] = source.call_finish(result).unpack()
        except GLib.Error as error:
            done["error"] = error.message
    bus.call(app, "/Contacts", app, method, GLib.Variant(f"({signature})", args) if signature else None, None, 0, 8000, None, answered)
    wait(lambda: done, 9, method)
    if "error" in done:
        raise RuntimeError(done["error"])
    out = done["ok"][0] if done["ok"] else None
    return json.loads(out) if isinstance(out, str) and out[:1] in ("{", "[") else out


def state():
    return call("State")


def start():
    one = subprocess.Popen([daemon], stderr=log)
    atexit.register(one.kill)
    wait(lambda: bus.call_sync("org.freedesktop.DBus", "/", "org.freedesktop.DBus", "NameHasOwner", GLib.Variant("(s)", (app,)), None, 0, -1).unpack()[0], 10, "the service didn't start")
    return one


def kill(one):
    one.send_signal(signal.SIGKILL)
    one.wait()


def ticks(one):  # of the processor, and how often it was woken
    stat = pathlib.Path(f"/proc/{one.pid}/stat").read_text().rsplit(")", 1)[1].split()
    switches = sum(int(line.split()[1]) for task in pathlib.Path(f"/proc/{one.pid}/task").iterdir() for line in (task / "status").read_text().splitlines() if "voluntary_ctxt" in line)
    return int(stat[11]) + int(stat[12]), switches


def save(**fields):
    return call("Save", "s", json.dumps(fields))


def names():
    return sorted(one["name"] for one in call("List"))


def refused(method, signature, *args):
    try:
        call(method, signature, *args)
    except RuntimeError as error:
        return str(error)
    raise AssertionError(f"{method} said yes")


window = Window()
one = start()

# it starts empty, with one book, no account and no connection
now = state()
assert [c["contacts"] for c in now["books"]] == [0] and not now["accounts"] and not now["notices"], now
sockets = [os.readlink(f) for f in pathlib.Path(f"/proc/{one.pid}/fd").iterdir() if os.path.islink(f)]
inet = {line.split()[9] for name in ("tcp", "tcp6", "udp", "udp6") for line in pathlib.Path(f"/proc/{one.pid}/net/{name}").read_text().splitlines()[1:]}
assert not [s for s in sockets if s.startswith("socket:[") and s[8:-1] in inet], "it has a connection"

# what was answered survives the worst end, every time
for i in range(8):
    made = save(first=f"Person {i}", phones=[{"value": f"555000{i}"}])
    kill(one)
    with sqlite3.connect(f"file:{kept}?mode=ro", uri=True) as db:
        assert made["id"] in [row[0] for row in db.execute("SELECT id FROM items")], i
    one = start()
assert names() == [f"Person {i}" for i in range(8)]
# also a merge, an undo and a deletion
ids = [one["id"] for one in call("List")]
merged = call("Merge", "sb", json.dumps(ids[:2]), False)
kill(one)
one = start()
assert len(names()) == 7
call("Undo", "sb", merged["undo"], False)
kill(one)
one = start()
assert names() == [f"Person {i}" for i in range(8)]
gone = call("Remove", "s", json.dumps(ids[2:3]))
kill(one)
one = start()
assert len(names()) == 7
call("Undo", "sb", gone["undo"], False)
assert names() == [f"Person {i}" for i in range(8)]
for path in kept.parent.rglob("*"):
    assert path.stat().st_mode & 0o77 == 0 or path.is_dir(), path
assert kept.parent.stat().st_mode & 0o77 == 0, "others can look in"

# killed at any moment, while changes come one after the other: whole, and with all that was answered
for turn in range(12):
    answered, asked = [], {"n": 0, "open": 0}

    def send():
        n = asked["n"]
        asked["n"] += 1
        asked["open"] += 1

        def done(source, result):
            asked["open"] -= 1
            try:
                source.call_finish(result)
                answered.append(n)
            except GLib.Error:
                pass
        bus.call(app, "/Contacts", app, "Save", GLib.Variant("(s)", (json.dumps({"first": f"t{turn}-{n}"}),)), None, Gio.DBusCallFlags.NO_AUTO_START, 3000, None, done)
    end = time.monotonic() + random.uniform(0.005, 0.12)
    while time.monotonic() < end:
        if asked["open"] < 50:
            send()
        loop.iteration(False)
    kill(one)
    wait(lambda: not asked["open"], 5, "the bus owes an answer")
    one = start()
    there = set(names())
    missing = [n for n in answered if f"t{turn}-{n}" not in there]
    assert not missing, (turn, missing)
    assert not state()["notices"], state()["notices"]  # it wasn't damaged
print(f"{len(names()) - 8} contacts in 12 violent ends")

second = subprocess.run([daemon], capture_output=True, text=True, timeout=20)
assert second.returncode == 1 and "already running" in second.stderr, second
for args in ('{}', "rubbish", '{"id": 99999, "first": "x"}', '{"first": "x", "birthday": "1985-02-30"}'):
    assert refused("Save", "s", args)
assert refused("Remove", "s", "[99999]") and refused("Undo", "sb", "nothing", True) and refused("Merge", "sb", "[1]", False)
assert call("Birthdays", "ss", "x", "y") == []
before = names()
call("RemoveAccount", "s", "")
assert names() == before

# the window is asked to come
call("Show", "x", 7)
wait(lambda: window.asked, what="no window")
assert window.asked[-1] == (7,), window.asked

# idle: nothing at all, also with contacts
time.sleep(0.7)
before = ticks(one)
time.sleep(5)
after = ticks(one)
assert after == before, f"it works while there is nothing to do: {before} {after}"

# killed when it had only begun to write
kill(one)
(kept.parent / "contacts.db-journal").touch()
one = start()

# a disk where nothing can be written: it says no and nothing changes
before = call("List")
os.chmod(kept.parent, 0o500)
if os.access(kept.parent, os.W_OK):
    print("root can write anywhere: the refused change wasn't tried")
else:
    assert refused("Save", "s", json.dumps({"id": before[0]["id"], "first": "x"}))
    assert refused("Merge", "sb", json.dumps([before[0]["id"], before[1]["id"]]), False)
    assert call("List") == before
os.chmod(kept.parent, 0o700)

# out to a file, and back into another book; never twice
path = home / "out.vcf"
total = call("Export", "sss", str(path), "", "[]")
assert total == len(before) and path.stat().st_mode & 0o77 == 0, "others can read the file"
other = call("SaveBook", "s", json.dumps({"name": "Other"}))
look = call("Look", "ss", str(path), other)
assert look["contacts"] == look["fresh"] == total and not look["problem"], look
done = call("Import", "ssb", str(path), other, False)
assert done["added"] == total and not done["bad"], done
again = call("Import", "ssb", str(path), other, True)
assert again["added"] == again["updated"] == 0 and again["kept"] == total, again
call("Undo", "sb", done["undo"], False)
assert next(c["contacts"] for c in state()["books"] if c["id"] == other) == 0
assert call("Import", "ssb", "/dev/zero", other, False)["added"] == 0

# the database is damaged: it goes on from the twin, and with that one gone too, from the copy of the day
kill(one)
kept.write_bytes(b"\0" * 5000)
one = start()
assert [n["kind"] for n in state()["notices"]] == ["recovered"] and call("List") == before
call("ClearNotice", "s", "")
kill(one)
copies = sorted((kept.parent / "backups").glob("20*.db"))
assert len(copies) in (1, 2), copies
with sqlite3.connect(copies[-1]) as db:
    had = db.execute("SELECT count(*) FROM items").fetchone()[0]
for name in ("contacts.db", "contacts.db.twin"):
    kept.with_name(name).write_bytes(b"\0" * 5000)
one = start()
assert [n["kind"] for n in state()["notices"]] == ["recovered"], state()["notices"]
assert len(list(kept.parent.glob("*.broken-*"))) == 3
assert len(names()) == had > 0

# the assistant reads, and that is all
messages = [{"id": 1, "method": "initialize", "params": {"protocolVersion": "2025-06-18"}}, {"method": "notifications/initialized"}, {"id": 2, "method": "tools/list"},
            {"id": 3, "method": "tools/call", "params": {"name": "search_contacts", "arguments": {"text": "555 0000"}}}, {"id": 4, "method": "tools/call", "params": {"name": "list_birthdays"}},
            {"id": 5, "method": "tools/call", "params": {"name": "remove_contact"}}, {"id": 6, "method": "tools/call", "params": {"name": "list_birthdays", "arguments": {"from": "rubbish"}}}]
asked = subprocess.Popen([daemon, "--mcp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
said = [json.loads(line) for line in asked.communicate("".join(json.dumps({"jsonrpc": "2.0", **m}) + "\n" for m in messages) + "rubbish\n", timeout=30)[0].splitlines()]
assert [m["id"] for m in said] == [1, 2, 3, 4, 5, 6, None] and all(t["annotations"]["readOnlyHint"] for t in said[1]["result"]["tools"])
found = json.loads(said[2]["result"]["content"][0]["text"])
assert [e["name"] for e in found["contacts"]] == ["Person 0"], found
assert "error" in said[4] and said[5]["result"]["isError"] and "error" in said[6]
kill(one)
log.seek(0)
text = log.read()
assert "Person" not in text and "5550" not in text, "contacts are in the log"
print("ok")
