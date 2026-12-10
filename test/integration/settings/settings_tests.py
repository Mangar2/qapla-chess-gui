#!/usr/bin/env python3
"""Settings tests -- every setting of an area can be set over the remote control.

tournament_settings takes its parameters from the settings definitions of qapla-engine-tester,
the ones a tournament state file is read with. So the test does not list them: it reads the
schema the GUI publishes, sets every parameter in it on its own, and checks that the answer --
the complete configuration afterwards -- carries the value. A key added to the definitions is
tested here without a change; a text parameter needs a sample value below, and the test fails
by name until it has one, because no value can be made up for a text in general.

A value of another type is made from the default the schema names: a switch the other way
round, a number two higher, a decimal a quarter higher -- a value that differs from the default
is the only kind whose arrival says anything.
"""

import json
import re
import sys
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import engines as ec  # noqa: E402

TOOL = "tournament_settings"
PAIR = [ec.DIAG, ec.DIAG_B]

# Text parameters need a value the setting accepts. "{sandbox}" and "{openings}" are replaced
# with the test's directory and its opening book. engine.<key> is a key of an engine entry.
TEXT_SAMPLES = {
    "tournament_type": "gauntlet",
    "tournament_event": "Remote Event",
    "openings_file": "{openings}",
    "openings_order": "random",
    "openings_plies": "8",
    "openings_policy": "encounter",
    "openings_variant": "chess960",
    "pgnoutput_file": "{sandbox}/remote.pgn",
    "pgnoutput_notation": "lan",
    "each_dir": "{sandbox}",
    "each_proto": "xboard",
    "each_tc": "1+0.5",
    "each_trace": "all",
    "each_restart": "on",
    "engine.name": "Remote Name",
    "engine.author": "Remote Author",
    # An existing file; the engine is configured, never started.
    "engine.cmd": "{openings}",
    "engine.dir": "{sandbox}",
    "engine.args": "-remote",
    "engine.proto": "xboard",
    "engine.trace": "all",
    "engine.restart": "on",
}

# Engine options have no fixed names; one is enough to see that they arrive.
EACH_OPTION = ("each_option_Hash", "64")
ENGINE_OPTION = ("option_Hash", "32")


def _call(session, args: Dict[str, Any]) -> Tuple[bool, Any]:
    """One call of the tool: whether it succeeded, and the configuration or the reason."""
    answer = session.call(TOOL, args)
    content = answer.get("content", "")
    if not answer.get("ok"):
        return False, content
    try:
        return True, json.loads(content)
    except json.JSONDecodeError:
        return False, f"the answer is not JSON: {content[:200]}"


def _schema(session) -> Optional[Dict[str, Any]]:
    for tool in session.tools():
        function = tool.get("function", tool)
        if function.get("name") == TOOL:
            return function.get("parameters")
    return None


def _default(description: str) -> Optional[str]:
    match = re.search(r"\(Default: '?([^)']*)'?\)\s*$", description)
    return match.group(1) if match else None


def _sample(key: str, spec: Dict[str, Any], fixtures: Dict[str, str]) -> Tuple[bool, Any]:
    """A value for a parameter: made from its default, or taken from TEXT_SAMPLES."""
    kind = spec.get("type")
    default = _default(spec.get("description", ""))
    if kind == "boolean":
        return True, default != "true"
    if kind == "integer":
        try:
            return True, int(default) + 2
        except (TypeError, ValueError):
            return True, 2
    if kind == "number":
        try:
            return True, float(default) + 0.25
        except (TypeError, ValueError):
            return True, 0.5
    if key in TEXT_SAMPLES:
        return True, TEXT_SAMPLES[key].format(**fixtures)
    return False, None


def _same(expected: Any, actual: Any) -> bool:
    if isinstance(expected, float) or isinstance(actual, float):
        try:
            return abs(float(expected) - float(actual)) < 1e-9
        except (TypeError, ValueError):
            return False
    return expected == actual


def _every_tournament_setting_arrives(session, _results):
    sandbox = Path(session.config_dir)
    fixtures = {"sandbox": str(sandbox), "openings": str(sandbox / "openings.pgn")}
    schema = _schema(session)
    if schema is None:
        return False, f"the remote control does not offer {TOOL}"
    properties = schema.get("properties", {})
    engine_keys = properties.get("engine", {}).get("items", {}).get("properties", {})

    # The tournament needs participants, a book and a PGN file before its other parts can be
    # checked: each part is checked complete, and these are the values without a default.
    ok, answer = _call(session, {
        "engine": [{"conf": ec.DIAG}, {"conf": ec.DIAG_B}],
        "openings_file": fixtures["openings"],
        "pgnoutput_file": TEXT_SAMPLES["pgnoutput_file"].format(**fixtures),
    })
    if not ok:
        return False, f"setting engines and book failed: {answer}"

    problems: List[str] = []
    checked = 0

    def check(name: str, args: Dict[str, Any], found) -> None:
        nonlocal checked
        ok, answer = _call(session, args)
        if not ok:
            problems.append(f"{name}: refused: {answer}")
            return
        checked += 1
        verdict = found(answer)
        if verdict:
            problems.append(f"{name}: {verdict}")

    def unique_found(name: str, value: Any):
        def found(answer):
            # A switched-off adjudication has no section, as the window stores it: its keys are
            # not reported at all.
            if name.endswith("_active") and value is False:
                return None if answer.get(name) in (None, False) else f"still {answer.get(name)!r}"
            return None if _same(value, answer.get(name)) else f"sent {value!r}, reported {answer.get(name)!r}"
        return found

    # Groups that occur once, the global settings ("each") last: they stay in force and would
    # take the place of an engine's own value in the checks after them.
    names = sorted(name for name in properties if name != "engine")
    names = [n for n in names if not n.startswith("each_")] + [n for n in names if n.startswith("each_")]
    for name in names:
        if name.startswith("each_"):
            continue
        has, value = _sample(name, properties[name], fixtures)
        if not has:
            problems.append(f"{name}: no sample value -- add one to TEXT_SAMPLES")
            continue
        check(name, {name: value}, unique_found(name, value))

    # Every key of an engine entry.
    for key in sorted(engine_keys):
        if key == "conf":
            check("engine.conf", {"engine": [{"conf": ec.DIAG_B}, {"conf": ec.DIAG}]},
                  lambda a: None if a["engine"][0].get("name") == ec.DIAG_B
                  else f"first engine is {a['engine'][0].get('name')!r}")
            continue
        has, value = _sample(f"engine.{key}", engine_keys[key], fixtures)
        if not has:
            problems.append(f"engine.{key}: no sample value -- add one to TEXT_SAMPLES")
            continue
        check(f"engine.{key}",
              {"engine": [{"conf": ec.DIAG, key: value}, {"conf": ec.DIAG_B}]},
              lambda a, k=key, v=value: None if _same(v, a["engine"][0].get(k))
              else f"sent {v!r}, reported {a['engine'][0].get(k)!r}")
    # An engine's own value must differ from the global one: equal on every engine, the GUI
    # rightly reports it as the global setting.
    option_key, option_value = ENGINE_OPTION
    ok, current = _call(session, {})
    if ok and str(current.get("each_option_Hash")) == option_value:
        option_value = str(int(option_value) + 16)
    check(f"engine.{option_key}",
          {"engine": [{"conf": ec.DIAG, option_key: option_value}, {"conf": ec.DIAG_B}]},
          lambda a: None if a["engine"][0].get(option_key) == option_value
          else f"reported {a['engine'][0].get(option_key)!r}; first engine {a['engine'][0]!r}, "
               f"global hash {a.get('each_option_Hash')!r}")

    # The global engine settings: in force for every engine, reported either as the global
    # setting or -- where the GUI has no global control for it -- with every engine.
    def each_found(name: str, value: Any):
        key = name[len("each_"):]
        def found(answer):
            if _same(value, answer.get(name)):
                return None
            engines = answer.get("engine", [])
            if engines and all(_same(value, engine.get(key)) for engine in engines):
                return None
            return f"sent {value!r}, reported {answer.get(name)!r} and {[e.get(key) for e in engines]!r}"
        return found

    for name in names:
        if not name.startswith("each_"):
            continue
        has, value = _sample(name, properties[name], fixtures)
        if not has:
            problems.append(f"{name}: no sample value -- add one to TEXT_SAMPLES")
            continue
        check(name, {name: value}, each_found(name, value))
    check(EACH_OPTION[0], {EACH_OPTION[0]: EACH_OPTION[1]}, each_found(*EACH_OPTION))

    if problems:
        return False, f"{len(problems)} of {checked + len(problems)} settings did not arrive: " + "; ".join(problems)
    return True, f"all {checked} settings arrived"


def _refused_call_changes_nothing(session, _results):
    ok, before = _call(session, {})
    if not ok:
        return False, f"reading the settings failed: {before}"
    for args in ({"tournament_games": "two"}, {"tournament_gamez": 2},
                 {"tournament_games": 7, "openings_order": "sideways"},
                 # One time control for all engines (each_tc): an engine's own is not offered.
                 {"engine": [{"conf": ec.DIAG, "tc": "1+0"}, {"conf": ec.DIAG_B}]}):
        ok, _answer = _call(session, args)
        if ok:
            return False, f"{args} was accepted"
    ok, after = _call(session, {})
    if before != after:
        return False, "a refused call changed the settings"
    return True, "refused calls changed nothing"


def get_tests() -> List[Dict[str, Any]]:
    return [
        {
            "name": "settings-tournament-every-key",
            "description": "Every parameter of tournament_settings is set and comes back in its answer",
            "engines": PAIR,
            "steps": [],
            "validators": [{"type": "custom", "check": _every_tournament_setting_arrives}],
        },
        {
            "name": "settings-tournament-refused-changes-nothing",
            "description": "A call with one refused parameter leaves every setting as it was",
            "engines": PAIR,
            "steps": [],
            "validators": [{"type": "custom", "check": _refused_call_changes_nothing}],
        },
    ]
