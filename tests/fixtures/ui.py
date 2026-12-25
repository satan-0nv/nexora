"""Uses a window the way a screen reader does: by the names of what is in it.

    ui.py APP read                  all the texts that are visible
    ui.py APP press NAME            presses the button or the switch called NAME
    ui.py APP type NAME TEXT        writes in the field called NAME
    ui.py APP state NAME            "on", "off", "missing"...
    ui.py APP choose NAME           selects the line of a list that contains NAME
Waits up to 10 seconds for what it looks for (WAIT=seconds in the environment).
"""
import os
import sys
import time
import warnings

import gi

gi.require_version("Atspi", "2.0")
from gi.repository import Atspi, GLib  # noqa: E402

# It calls one of its own functions old, and has no other.
warnings.filterwarnings("ignore", category=DeprecationWarning)
app, action, *rest = sys.argv[1:]
limit = float(os.environ.get("WAIT", "10"))
Atspi.init()


def children(node):
    try:
        for index in range(node.get_child_count()):
            child = node.get_child_at_index(index)
            if child is not None:
                yield child
    except GLib.Error:
        return


def walk(node):
    """Everything below this one that is on the screen."""
    for child in children(node):
        try:
            states = child.get_state_set()
            shown = states.contains(Atspi.StateType.SHOWING) or child.get_role() == Atspi.Role.APPLICATION
        except GLib.Error:
            continue
        if shown:
            yield child
            yield from walk(child)


def everything():
    for program in children(Atspi.get_desktop(0)):
        try:
            if app in (program.get_name() or ""):
                yield from walk(program)
        except GLib.Error:
            continue


def text(node):
    try:
        name = node.get_name() or ""
        if not name and node.get_text_iface():
            name = Atspi.Text.get_text(node, 0, -1)
        return name
    except GLib.Error:
        return ""


def find(name, wanted):
    end = time.time() + limit
    while True:
        for node in everything():
            try:
                if text(node) == name and wanted(node):
                    return node
            except GLib.Error:
                continue
        if time.time() > end:
            return None
        time.sleep(0.2)


def useful(node):
    return node.get_action_iface() is not None and node.get_state_set().contains(Atspi.StateType.SENSITIVE)


if action == "read":
    seen = []
    for node in everything():
        line = text(node).strip()
        if line and line not in seen[-3:]:
            seen.append(line)
    print("\n".join(seen))
elif action == "press":
    found = find(rest[0], useful)
    if found is None:
        sys.exit(f"nothing to press is called {rest[0]!r}")
    # A switch says "toggle", a button "click".
    names = [Atspi.Action.get_action_name(found, i) for i in range(Atspi.Action.get_n_actions(found))]
    best = next((i for i, name in enumerate(names) if name in ("click", "toggle", "press", "activate")), 0)
    if not Atspi.Action.do_action(found, best):
        sys.exit("it did not react")
elif action == "type":
    found = find(rest[0], lambda node: node.get_editable_text_iface() is not None)
    if found is None:
        sys.exit(f"no field is called {rest[0]!r}")
    Atspi.EditableText.set_text_contents(found, rest[1])
elif action == "state":
    limit = 0
    found = find(rest[0], lambda node: True)
    if found is None:
        print("missing")
    else:
        states = found.get_state_set()
        print("on" if states.contains(Atspi.StateType.CHECKED) or states.contains(Atspi.StateType.PRESSED) else "off",
              "" if states.contains(Atspi.StateType.SENSITIVE) else "disabled")
elif action == "choose":
    end = time.time() + limit
    while time.time() < end:
        for node in everything():
            try:
                if node.get_role() in (Atspi.Role.TABLE_CELL, Atspi.Role.LIST_ITEM) and rest[0] in text(node):
                    parent = node.get_parent()
                    if parent.get_selection_iface() and Atspi.Selection.select_child(parent, node.get_index_in_parent()):
                        sys.exit(0)
            except GLib.Error:
                continue
        time.sleep(0.2)
    sys.exit(f"no line contains {rest[0]!r}")
else:
    sys.exit(__doc__)
