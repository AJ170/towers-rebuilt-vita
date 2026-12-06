"""va_lang_route.py N OUT.json OUT2.json: button presses for vita-agent's "input submit".
OUT: chooses the N-th language of the title's row: RIGHT N times (LEFT for a negative N; the row starts at the language kept), CROSS (the language taken: the main menu).
OUT2: a new game from there: CROSS twice (the menu's first line, the difficulty), then START (the opening film skipped).
Start OUT about 20 s after the game, when the title stands."""
import json
import sys

n, out, out2 = int(sys.argv[1]), sys.argv[2], sys.argv[3]


def route(steps):
    ev, t = [], 0
    for button, after in steps:
        ev.append({"at_us": t, "buttons": [button]})
        ev.append({"at_us": t + 120000, "buttons": []})
        t += after
    return {"duration_us": t, "events": ev}


json.dump(route([("RIGHT" if n > 0 else "LEFT", 300000)] * abs(n) + [("CROSS", 5000000)]), open(out, "w"))
json.dump(route([("CROSS", 4000000), ("CROSS", 6000000), ("START", 1000000)]), open(out2, "w"))
