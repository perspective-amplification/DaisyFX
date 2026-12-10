# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Oliver Gardiner
"""Converts the built-in configuration configs/default.json into a
configuration record (docs/design/configurations.md) in
effects/defaultconfiguration.h, with the factory chains it names from
chains/*.json converted into chain records (docs/design/chains.md) and
copied into it. The firmware builds every chain from its configuration's
record, so the chains have no header of their own.

    python tools/chains/chainc.py          # write the header
    python tools/chains/chainc.py --check  # fail if the header is out of date
    python tools/chains/chainc.py --config my.json --out my.bin
        # compile another configuration into a record file, to upload with
        # PUT_CONFIGURATION (tools/link-test); factory chains by key as in
        # configs/default.json

The record layout here must match core/chain/chain.cpp; the host tests
(tests/host/chaintests.cpp) decode every record, encode it again and
compare, and build each chain from the real effects. This script checks
structure and references; whether a (node, parameter ID) exists is checked
by the host tests, which know the effects.

JSON format, one chain per file:

{
  "key": "sandman", "name": "Sandman", "schema": 1,
  "envelope": "drive",            # node the LED's envelope follows (optional)
  "pulse": "delay",               # node the tempo pulse follows (optional)
  "tempo": 3,                     # control tap tempo writes, in BPM (optional)
  "tree": {"series": [            # or "parallel"; node 0, named "root"
    {"effect": "drive", "as": "drive"},
    {"parallel": [...], "as": "split"}
  ]},
  "fixed": [{"node": "drive", "id": 2, "value": 0.5, "note": "Asym"}],
  "start": [{"node": "delay", "id": 1, "value": 0.3}],   # starting values (optional):
                                  # an editable inner parameter's default in this
                                  # chain; sounds and the app can still change it
  "controls": [{
    "id": 0, "name": "K1 Level", "kind": "value",   # value, enum, time, integer
    "min": -18, "max": 6, "default": -3,
    "knob": {"index": 0, "curve": "lin"},           # or "encoder": {"index", "step", "reversed"}, or "button": 0
    "macro": "mix", "primary": true,
    "row": "auto",                                  # a number, "auto" or "hidden"
    "scale": 100,                                   # display scale (optional)
    "options": ["2", {"display": "3", "label": "Three"}],  # enum
    "wrap": true,                                   # enum, default true
    "tempoName": "Tempo", "modeToggle": 1, "tempoLink": 3,  # time
    "map": [{"to": "tone", "id": 4, "scale": 1, "offset": 0,
             "kind": "linear", "when": {"control": 1, "option": 1}, "note": "Level"}]
  }]
}

"note" fields are free text for readers and are ignored.

Configuration format (configs/default.json; core/config/config.cpp reads
the record):

{
  "name": "Default",
  "chains": [
    {"effect": "delay"},           # a single effect, by type key
    {"chain": "sandman"},          # a factory chain, chains/sandman.json
    {"chain": {...}}               # a chain written out, as above
  ],
  "sounds": [{
    "chain": "sandman", "name": "Solo",       # name optional: the chain's
    "useTempo": false,                        # apply its saved tempo
    "schema": 2,                              # the chain's, needed with values for an effect
    "values": [{"id": 2, "value": -24, "node": 0}]
  }]
}
"""

import argparse
import json
import pathlib
import re
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
CHAINS = ROOT / "chains"
CONFIG = ROOT / "configs" / "default.json"
CONFIG_HEADER = ROOT / "effects" / "defaultconfiguration.h"
CONFIG_FORMAT, MAX_CHAINS, MAX_SOUNDS, MAX_VALUES = 1, 48, 64, 64
SOUND_USE_TEMPO = 1

FORMAT, FORMAT_PLAIN = 2, 1    # 2 only for a chain with starting values
MAX_STARTS = 64
KEY_LEN, NAME_LEN, OPTION_LEN = 16, 24, 16
MAX_NODES, MAX_DEPTH, MAX_CONTROLS, MAX_FIXED, MAX_MAPPINGS, MAX_OPTIONS = 32, 6, 32, 128, 64, 16
NONE = 255
ROW_HIDDEN, ROW_AUTO = 255, 254

KINDS = {"value": 0, "enum": 1, "time": 2, "integer": 3}
CURVES = {"lin": 0, "log": 1, "log_a": 2, "reverse_log": 3, "w_taper": 4, "squared": 5, "cubed": 6}
MACROS = {"none": 0, "mix": 1, "depth": 2, "rate": 3, "feedback": 4, "subdivision": 5}
MAPPING_KINDS = {"linear": 0, "reciprocal": 1}
FLAG_PRIMARY, FLAG_WRAP, FLAG_REVERSED, FLAG_SCALED = 1, 2, 4, 8


class ChainError(Exception):
    pass


def fail(path, message):
    raise ChainError(f"{path.name}: {message}")


def check_keys(path, obj, allowed, where):
    extra = set(obj) - set(allowed)
    if extra:
        fail(path, f"{where}: unknown field(s) {', '.join(sorted(extra))}")


def text(path, s, cap, where, allow_empty=False, key=False):
    if not isinstance(s, str):
        fail(path, f"{where}: not a string")
    if key and not re.fullmatch(r"[a-z0-9_]+", s):
        fail(path, f"{where}: '{s}' is not a type key (a-z, 0-9, _)")
    if not allow_empty and not s:
        fail(path, f"{where}: empty")
    if any(not (0x20 <= ord(c) <= 0x7E) for c in s):
        fail(path, f"{where}: '{s}' has characters outside printable ASCII")
    if len(s) > cap - 1:
        fail(path, f"{where}: '{s}' is longer than {cap - 1} characters")
    return s


class Writer:
    def __init__(self):
        self.b = bytearray()

    def u8(self, v):
        if not 0 <= v <= 255:
            raise ValueError(v)
        self.b.append(v)

    def u16(self, v):
        self.b += struct.pack("<H", v)

    def f32(self, v):
        self.b += struct.pack("<f", float(v))

    def s(self, v):
        data = v.encode("ascii")
        self.u8(len(data))
        self.b += data


def build_tree(path, tree):
    """Flattens the tree in pre-order. Returns (nodes, names), where each node
    is (kind, parent, key) and names maps a node name to its index."""
    nodes, names = [], {"root": 0}

    def visit(entry, parent, depth):
        if not isinstance(entry, dict):
            fail(path, "tree: each node is an object")
        check_keys(path, entry, ("effect", "series", "parallel", "as", "note"), "tree")
        kinds = [k for k in ("effect", "series", "parallel") if k in entry]
        if len(kinds) != 1:
            fail(path, "tree: each node has exactly one of effect, series, parallel")
        if depth > MAX_DEPTH:
            fail(path, f"tree: deeper than {MAX_DEPTH}")
        index = len(nodes)
        if index >= MAX_NODES:
            fail(path, f"tree: more than {MAX_NODES} nodes")
        if "as" in entry:
            if parent == NONE:
                fail(path, "tree: the root block is named 'root'")
            name = entry["as"]
            if name in names:
                fail(path, f"tree: node name '{name}' used twice")
            names[name] = index
        kind = kinds[0]
        if kind == "effect":
            if parent == NONE:
                fail(path, "tree: node 0 must be a series or parallel block")
            nodes.append((0, parent, text(path, entry["effect"], KEY_LEN, "tree effect", key=True)))
            return
        children = entry[kind]
        if not isinstance(children, list) or not children:
            fail(path, f"tree: a {kind} block needs at least one child")
        nodes.append((1 if kind == "series" else 2, parent, ""))
        for child in children:
            visit(child, index, depth + 1)

    visit(tree, NONE, 0)
    return nodes, names


def node_ref(path, names, name, where):
    if name not in names:
        fail(path, f"{where}: no node named '{name}'")
    return names[name]


def number(path, obj, field, where, default=None):
    v = obj.get(field, default)
    if not isinstance(v, (int, float)) or isinstance(v, bool):
        fail(path, f"{where}: {field} is not a number")
    return v


def load(path):
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as e:
        fail(path, f"not valid JSON: {e}")


def convert(path, chain=None):
    """Returns (key, record, schema) for the chain in path, or for chain, a
    chain written out inside the configuration in path."""
    inline = chain is not None
    if not inline:
        chain = load(path)
    if not isinstance(chain, dict):
        fail(path, "a chain is a JSON object")
    check_keys(path, chain, ("key", "name", "schema", "envelope", "pulse", "tempo", "tree",
                             "fixed", "start", "controls", "note"), "chain")
    key = text(path, chain.get("key"), KEY_LEN, "key", key=True)
    if not inline and path.stem != key:
        fail(path, f"the file is named for its key: {key}.json")
    name = text(path, chain.get("name"), NAME_LEN, "name")
    schema = chain.get("schema", 1)
    if not isinstance(schema, int) or not 1 <= schema <= 0xFFFF:
        fail(path, "schema: 1-65535")
    nodes, names = build_tree(path, chain.get("tree"))

    fixed = []
    for f in chain.get("fixed", []):
        check_keys(path, f, ("node", "id", "value", "note"), "fixed")
        fixed.append((node_ref(path, names, f.get("node"), "fixed"), int(number(path, f, "id", "fixed")),
                      number(path, f, "value", "fixed")))
    if len(fixed) > MAX_FIXED:
        fail(path, f"more than {MAX_FIXED} fixed values")

    # Starting values: inner nodes only, not set twice and not fixed. Whether
    # the parameter exists, is editable and takes the value is checked when
    # the pedal builds the chain.
    starts, seen = [], set()
    for s_ in chain.get("start", []):
        check_keys(path, s_, ("node", "id", "value", "note"), "start")
        node = node_ref(path, names, s_.get("node"), "start")
        pid = int(number(path, s_, "id", "start"))
        if node == 0:
            fail(path, "start: a control's default is set on the control")
        if not 0 <= pid <= 255:
            fail(path, "start: id must be 0-255")
        if (node, pid) in seen:
            fail(path, f"start: {s_.get('node')} #{pid} given twice")
        if any(f[0] == node and f[1] == pid for f in fixed):
            fail(path, f"start: {s_.get('node')} #{pid} is fixed")
        seen.add((node, pid))
        starts.append((node, pid, number(path, s_, "value", "start")))
    if len(starts) > MAX_STARTS:
        fail(path, f"more than {MAX_STARTS} starting values")

    controls, mappings, ids = [], [], {}
    raw_controls = chain.get("controls", [])
    if len(raw_controls) > MAX_CONTROLS:
        fail(path, f"more than {MAX_CONTROLS} controls")
    for c in raw_controls:
        where = f"control {c.get('id')}"
        check_keys(path, c, ("id", "name", "kind", "min", "max", "default", "knob", "encoder", "button",
                             "macro", "primary", "row", "scale", "options", "wrap", "tempoName",
                             "modeToggle", "tempoLink", "map", "note"), where)
        cid = c.get("id")
        if not isinstance(cid, int) or not 0 <= cid <= 127:
            fail(path, f"{where}: id must be 0-127")
        if cid in ids:
            fail(path, f"{where}: id used twice")
        kind = KINDS.get(c.get("kind", "value"))
        if kind is None:
            fail(path, f"{where}: kind is one of {', '.join(KINDS)}")
        ids[cid] = c
        options = c.get("options", [])
        if kind == 1:
            if not 1 <= len(options) <= MAX_OPTIONS:
                fail(path, f"{where}: an enum has 1-{MAX_OPTIONS} options")
            lo, hi = 0, len(options) - 1
        else:
            if options:
                fail(path, f"{where}: only an enum has options")
            lo, hi = number(path, c, "min", where), number(path, c, "max", where)
        default = number(path, c, "default", where)
        if not lo <= default <= hi or lo > hi:
            fail(path, f"{where}: needs min <= default <= max")
        if kind in (1, 3) and any(v != int(v) for v in (lo, hi, default)):
            fail(path, f"{where}: whole numbers only")

        flags, binding, index, curve, step = 0, 0, NONE, 0, 0.01
        bindings = [b for b in ("knob", "encoder", "button") if b in c]
        if len(bindings) > 1:
            fail(path, f"{where}: one binding at most")
        if "knob" in c:
            binding, index = 1, int(c["knob"]["index"])
            curve = CURVES.get(c["knob"].get("curve", "lin"))
            if curve is None:
                fail(path, f"{where}: curve is one of {', '.join(CURVES)}")
        elif "encoder" in c:
            binding, index = 2, int(c["encoder"]["index"])
            step = number(path, c["encoder"], "step", where, 0.01)
            if c["encoder"].get("reversed", False):
                flags |= FLAG_REVERSED
        elif "button" in c:
            binding, index = 3, int(c["button"])
        macro = MACROS.get(c.get("macro", "none"))
        if macro is None:
            fail(path, f"{where}: macro is one of {', '.join(MACROS)}")
        if macro and c.get("primary", True):
            flags |= FLAG_PRIMARY
        if kind == 1 and c.get("wrap", True):
            flags |= FLAG_WRAP
        scale = 1.0
        if "scale" in c:
            flags |= FLAG_SCALED
            scale = number(path, c, "scale", where)
        row = c.get("row", "auto")
        row = {"auto": ROW_AUTO, "hidden": ROW_HIDDEN}.get(row, row)
        if not isinstance(row, int) or not 0 <= row <= 255:
            fail(path, f"{where}: row is a number, 'auto' or 'hidden'")
        if kind != 2 and any(k in c for k in ("tempoName", "modeToggle", "tempoLink")):
            fail(path, f"{where}: tempoName, modeToggle and tempoLink are for time controls")
        opts = []
        for o in options:
            if isinstance(o, str):
                o = {"display": o}
            check_keys(path, o, ("display", "label"), f"{where} option")
            opts.append((text(path, o.get("display"), OPTION_LEN, f"{where} option"),
                         text(path, o.get("label", ""), NAME_LEN, f"{where} option label", allow_empty=True)))
        controls.append(dict(
            id=cid, kind=kind, flags=flags, binding=binding, index=index, curve=curve, macro=macro, row=row,
            min=lo, max=hi, default=default, step=step, scale=scale,
            name=text(path, c.get("name"), NAME_LEN, f"{where} name"),
            alt=text(path, c.get("tempoName", ""), NAME_LEN, f"{where} tempoName", allow_empty=True),
            toggle=c.get("modeToggle", NONE), link=c.get("tempoLink", NONE), options=opts))

        for m in c.get("map", []):
            check_keys(path, m, ("to", "id", "scale", "offset", "kind", "when", "note"), f"{where} map")
            mkind = MAPPING_KINDS.get(m.get("kind", "linear"))
            if mkind is None:
                fail(path, f"{where} map: kind is linear or reciprocal")
            when = m.get("when")
            cond, option = NONE, 0
            if when is not None:
                cond, option = when["control"], when["option"]
            mappings.append((cid, node_ref(path, names, m.get("to"), f"{where} map"),
                             int(number(path, m, "id", f"{where} map")), mkind,
                             number(path, m, "scale", f"{where} map", 1.0),
                             number(path, m, "offset", f"{where} map", 0.0), cond, option))
    if len(mappings) > MAX_MAPPINGS:
        fail(path, f"more than {MAX_MAPPINGS} mappings")

    # References between controls
    for c in controls:
        where = f"control {c['id']}"
        if c["toggle"] != NONE:
            t = ids.get(c["toggle"])
            if not t or t.get("kind") != "enum" or len(t.get("options", [])) != 2:
                fail(path, f"{where}: modeToggle must be a two-option enum control")
        if c["link"] != NONE:
            t = ids.get(c["link"])
            if not t or t.get("kind", "value") != "value" or c["toggle"] == NONE:
                fail(path, f"{where}: tempoLink must be a value control, with a modeToggle")
    for m in mappings:
        if m[6] != NONE:
            t = ids.get(m[6])
            if not t or t.get("kind") != "enum" or not 0 <= m[7] < len(t.get("options", [])):
                fail(path, f"control {m[0]} map: 'when' needs an enum control and one of its options")
    tempo = chain.get("tempo", NONE)
    if tempo != NONE and (tempo not in ids or ids[tempo].get("kind", "value") != "value"):
        fail(path, "tempo: must be a value control")
    envelope = node_ref(path, names, chain["envelope"], "envelope") if "envelope" in chain else NONE
    pulse = node_ref(path, names, chain["pulse"], "pulse") if "pulse" in chain else NONE

    # Encode, as chain::Encode() does
    w = Writer()
    w.u8(FORMAT if starts else FORMAT_PLAIN)
    w.s(key)
    w.s(name)
    w.u16(schema)
    w.u8(0)
    w.u8(tempo)
    w.u8(envelope)
    w.u8(pulse)
    w.u8(len(nodes))
    for kind, parent, nkey in nodes:
        w.u8(kind)
        w.u8(parent)
        if kind == 0:
            w.s(nkey)
    w.u8(len(fixed))
    for node, pid, value in fixed:
        w.u8(node)
        w.u8(pid)
        w.f32(value)
    w.u8(len(controls))
    for c in controls:
        body = Writer()
        for field in ("id", "kind", "flags", "binding", "index", "curve", "macro", "row"):
            body.u8(c[field])
        for field in ("min", "max", "default", "step", "scale"):
            body.f32(c[field])
        body.s(c["name"])
        body.s(c["alt"])
        body.u8(c["toggle"])
        body.u8(c["link"])
        body.u8(len(c["options"]))
        for display, label in c["options"]:
            body.s(display)
            body.s(label)
        w.u16(len(body.b))
        w.b += body.b
    w.u8(len(mappings))
    for control, node, pid, mkind, scale, offset, cond, option in mappings:
        w.u8(control)
        w.u8(node)
        w.u8(pid)
        w.u8(mkind)
        w.f32(scale)
        w.f32(offset)
        w.u8(cond)
        w.u8(option)
    if starts:
        w.u8(len(starts))
        for node, pid, value in starts:
            w.u8(node)
            w.u8(pid)
            w.f32(value)
    return key, bytes(w.b), schema


def convert_config(path, factory):
    """Returns the configuration record for path. factory maps a factory
    chain's key to (record, schema)."""
    cfg = load(path)
    check_keys(path, cfg, ("name", "chains", "sounds", "note"), "configuration")
    w = Writer()
    w.u8(CONFIG_FORMAT)
    w.s(text(path, cfg.get("name"), NAME_LEN, "name"))

    chains = cfg.get("chains", [])
    if not isinstance(chains, list) or len(chains) > MAX_CHAINS:
        fail(path, f"chains: a list of at most {MAX_CHAINS}")
    schemas = {}  # key -> schema, None for an effect (not known here)
    w.u8(len(chains))
    for i, entry in enumerate(chains):
        where = f"chains[{i}]"
        if not isinstance(entry, dict):
            fail(path, f"{where}: not an object")
        check_keys(path, entry, ("effect", "chain", "note"), where)
        if ("effect" in entry) == ("chain" in entry):
            fail(path, f"{where}: one of effect or chain")
        if "effect" in entry:
            key = text(path, entry["effect"], KEY_LEN, f"{where}.effect", key=True)
            record, schema = None, None
        elif isinstance(entry["chain"], str):
            key = text(path, entry["chain"], KEY_LEN, f"{where}.chain", key=True)
            if key not in factory:
                fail(path, f"{where}: no factory chain {key} (chains/{key}.json)")
            record, schema = factory[key]
        else:
            key, record, schema = convert(path, entry["chain"])
        if key in schemas:
            fail(path, f"{where}: a second chain with key {key}")
        schemas[key] = schema
        w.u8(0 if record is None else 1)
        w.s(key)
        if record is not None:
            if len(record) > 0xFFFF:
                fail(path, f"{where}: the chain record is too long")
            w.u16(len(record))
            w.b += record

    sounds = cfg.get("sounds", [])
    if not isinstance(sounds, list) or len(sounds) > MAX_SOUNDS:
        fail(path, f"sounds: a list of at most {MAX_SOUNDS}")
    w.u8(len(sounds))
    for i, sound in enumerate(sounds):
        where = f"sounds[{i}]"
        if not isinstance(sound, dict):
            fail(path, f"{where}: not an object")
        check_keys(path, sound, ("chain", "name", "useTempo", "schema", "values", "note"), where)
        key = text(path, sound.get("chain"), KEY_LEN, f"{where}.chain", key=True)
        if key not in schemas:
            fail(path, f"{where}: no chain {key} in this configuration")
        values = sound.get("values", [])
        if not isinstance(values, list) or len(values) > MAX_VALUES:
            fail(path, f"{where}.values: a list of at most {MAX_VALUES}")
        schema = sound.get("schema", schemas[key])
        if values and schema is None:
            fail(path, f"{where}: schema is needed with values for an effect")
        if schema is not None and (not isinstance(schema, int) or not 1 <= schema <= 0xFFFF):
            fail(path, f"{where}.schema: 1-65535")
        w.s(key)
        w.s(text(path, sound.get("name", ""), NAME_LEN, f"{where}.name", allow_empty=True))
        w.u8(SOUND_USE_TEMPO if sound.get("useTempo", False) else 0)
        w.u16(schema if values else 0)
        w.u8(len(values))
        seen = set()
        for j, v in enumerate(values):
            vwhere = f"{where}.values[{j}]"
            check_keys(path, v, ("node", "id", "value", "note"), vwhere)
            node, pid = int(v.get("node", 0)), int(number(path, v, "id", vwhere))
            if (node, pid) in seen:
                fail(path, f"{vwhere}: ({node}, {pid}) repeated")
            seen.add((node, pid))
            w.u8(node)
            w.u8(pid)
            w.f32(number(path, v, "value", vwhere))
    return bytes(w.b)


def render_config(data):
    out = [
        "// SPDX-License-Identifier: GPL-3.0-or-later",
        "// Copyright (c) 2026 Oliver Gardiner",
        "//",
        "// Generated by tools/chains/chainc.py from configs/default.json. Do not",
        "// edit: change the JSON and run python tools/chains/chainc.py.",
        "#ifndef PERSPECTIVE_DEFAULTCONFIGURATION_H",
        "#define PERSPECTIVE_DEFAULTCONFIGURATION_H",
        "",
        "#include <cstdint>",
        "",
        "namespace perspective {",
        "",
        "// The built-in configuration record (core/config/config.h)",
        "inline constexpr uint8_t kDefaultConfiguration[] = {",
    ]
    for i in range(0, len(data), 16):
        out.append("    " + ", ".join(f"0x{b:02X}" for b in data[i:i + 16]) + ",")
    out += ["};", "", "} // namespace perspective", "", "#endif // PERSPECTIVE_DEFAULTCONFIGURATION_H", ""]
    return "\n".join(out)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--check", action="store_true", help="fail if the header is out of date")
    parser.add_argument("--config", type=pathlib.Path, help="compile this configuration instead, to --out")
    parser.add_argument("--out", type=pathlib.Path, help="record file for --config")
    args = parser.parse_args()
    if (args.config is None) != (args.out is None):
        parser.error("--config and --out go together")
    try:
        records = [convert(p) for p in sorted(CHAINS.glob("*.json"))]
        factory = {k: (d, s) for k, d, s in records}
        if args.config is not None:
            record = convert_config(args.config, factory)
            if len(record) > 0xFFFF:
                raise ChainError(f"{args.config}: {len(record)} bytes, more than a configuration holds (65535)")
            args.out.write_bytes(record)
            print(f"{args.out}: {len(record)} bytes")
            return 0
        config = convert_config(CONFIG, factory)
    except ChainError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    outputs = [(CONFIG_HEADER, render_config(config))]
    if args.check:
        stale = [p for p, text_ in outputs if not p.exists() or p.read_text(encoding="utf-8") != text_]
        for p in stale:
            print(f"{p.relative_to(ROOT)} is out of date: run python tools/chains/chainc.py", file=sys.stderr)
        if stale:
            return 1
        print(f"{len(records)} chain(s) and the default configuration, header up to date")
        return 0
    for p, text_ in outputs:
        if not p.exists() or p.read_text(encoding="utf-8") != text_:
            p.write_text(text_, encoding="utf-8", newline="\n")
    print(f"{len(records)} chain(s): {', '.join(k for k, _, _ in records)}; "
          f"default configuration {len(config)} bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
