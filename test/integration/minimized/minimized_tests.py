#!/usr/bin/env python3
"""Minimized tests -- the remote control keeps answering while the window is minimized.

A minimized window draws nothing, and the frame loop sleeps instead of spinning. Every tool call
is carried out on the UI thread, in that loop, so a loop that only slept answered nothing: each
call ran into its timeout until the window was shown again (seen 2026-12-11 during a 15000-game
tournament). The loop is now woken for every call and otherwise runs a frame now and then for
autosave and the activity watch.

Minimizing a window from a script needs the window system; only Windows is driven here (user32
through ctypes), the test is skipped elsewhere and named as skipped in the summary.
"""

import ctypes
import sys
import time
from pathlib import Path
from typing import Any, Dict, List, Tuple

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

SW_MINIMIZE = 6
SW_RESTORE = 9


def _top_windows_of(pid: int) -> List[int]:
    user32 = ctypes.windll.user32
    found: List[int] = []
    callback_type = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)

    def collect(hwnd, _param):
        owner = ctypes.c_ulong()
        user32.GetWindowThreadProcessId(ctypes.c_void_p(hwnd), ctypes.byref(owner))
        if owner.value == pid and user32.IsWindowVisible(ctypes.c_void_p(hwnd)):
            found.append(hwnd)
        return True

    user32.EnumWindows(callback_type(collect), 0)
    return found


def _show(pid: int, command: int) -> Tuple[bool, str]:
    windows = _top_windows_of(pid)
    if not windows:
        return False, f"no visible window of process {pid}"
    for hwnd in windows:
        ctypes.windll.user32.ShowWindow(ctypes.c_void_p(hwnd), command)
    return True, ""


def _is_minimized(pid: int) -> bool:
    windows = _top_windows_of(pid)
    return bool(windows) and all(ctypes.windll.user32.IsIconic(ctypes.c_void_p(h)) for h in windows)


def _answers_while_minimized(session, _results):
    pid = session.process.pid
    done, why = _show(pid, SW_MINIMIZE)
    if not done:
        return False, f"could not minimize the GUI: {why}"
    try:
        time.sleep(1.0)
        if not _is_minimized(pid):
            return False, "the window did not become minimized"

        # 1. A minimized window must not spin: over a few idle seconds at most the occasional
        #    housekeeping frame (one per 10 s) may run.
        before = session.frame_report().get("count", 0)
        time.sleep(3.0)
        idle_frames = session.frame_report().get("count", 0) - before
        if idle_frames > 2:
            return False, f"the minimized window ran {idle_frames} frames in 3 s of idling"

        # 2. A tool call is answered at once, not after its timeout.
        start = time.monotonic()
        answer = session.call("get_status", {"type": "tournament"})
        took = time.monotonic() - start
        if not answer.get("ok", False):
            return False, f"get_status failed while minimized: {answer.get('content')}"
        if took > 2.0:
            return False, f"get_status took {took:.1f} s while minimized"

        # 3. The data endpoint goes through the same queue.
        start = time.monotonic()
        state = session.state()
        took_state = time.monotonic() - start
        if "activities" not in state or took_state > 2.0:
            return False, f"/state while minimized: {took_state:.1f} s, {str(state)[:200]}"

        return True, (f"minimized: {idle_frames} frames in 3 s idle, get_status in {took:.2f} s, "
                      f"/state in {took_state:.2f} s")
    finally:
        _show(pid, SW_RESTORE)


def get_tests() -> List[Dict[str, Any]]:
    return [
        {
            "name": "minimized-window-answers-the-remote-control",
            "description": "With the window minimized the loop sleeps, yet tool calls are answered at once",
            "platforms": ["Windows"],
            "steps": [],
            "validators": [
                {"type": "custom", "check": _answers_while_minimized},
            ],
        },
    ]
