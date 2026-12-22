"""Millisecond checks for bug classes that need no compiler. Each rule names the bug it came from.

Silence a deliberate exception on its line with `// lint-ok: <rule> <why>`.
"""
from __future__ import annotations

import json
import re
from pathlib import Path

SOURCE_GLOBS = ("Source/HorseGame/**/*.cpp", "Source/HorseGame/**/*.h")


def strip_code(text: str) -> str:
    """Blanks comments and string/char literals, keeping offsets and newlines."""
    out = list(text)
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
            for k in range(i, j):
                out[k] = " "
            i = j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            for k in range(i, j):
                if out[k] != "\n":
                    out[k] = " "
            i = j
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c:
                j += 2 if text[j] == "\\" else 1
            for k in range(i + 1, min(j, n)):
                if out[k] != "\n":
                    out[k] = " "
            i = j + 1
        else:
            i += 1
    return "".join(out)


def line_of(text: str, pos: int) -> int:
    return text.count("\n", 0, pos) + 1


def allowed(lines: list[str], line: int, rule: str) -> bool:
    return 0 < line <= len(lines) and f"lint-ok: {rule}" in lines[line - 1]


def match_paren(code: str, open_pos: int) -> int:
    depth = 0
    for i in range(open_pos, len(code)):
        if code[i] == "(":
            depth += 1
        elif code[i] == ")":
            depth -= 1
            if depth == 0:
                return i
    return -1


IF_RE = re.compile(r"\bif\s*(?:constexpr\s*)?\(")
LOG_RE = re.compile(r"\s*(UE_LOG|UE_CLOG)\b")


def rule_ue_log_unbraced(path: Path, text: str, code: str, lines: list[str]) -> list[str]:
    """#80: `if (...) UE_LOG(...); else ...` fails to compile once UE_LOG expands to its own if."""
    out = []
    for m in IF_RE.finditer(code):
        close = match_paren(code, m.end() - 1)
        if close < 0:
            continue
        body = LOG_RE.match(code, close + 1)
        if not body:
            continue
        depth, j = 0, body.end()
        while j < len(code):
            if code[j] == "(":
                depth += 1
            elif code[j] == ")":
                depth -= 1
            elif code[j] == ";" and depth == 0:
                break
            j += 1
        if re.match(r"\s*else\b", code[j + 1:]):
            ln = line_of(code, m.start())
            if not allowed(lines, ln, "ue-log-unbraced"):
                out.append(f"{path}:{ln}: ue-log-unbraced: brace the if/else around {body.group(1)} (it expands to its own if)")
    return out


CAPSULE_RE = re.compile(r"Get(?:Scaled|Unscaled)CapsuleRadius\s*\(")


def rule_capsule_as_body(path: Path, text: str, code: str, lines: list[str]) -> list[str]:
    """#76, #79: probes measured contact with the movement capsule, 122 cm short of the real body."""
    out = []
    for m in CAPSULE_RE.finditer(code):
        ln = line_of(code, m.start())
        if not allowed(lines, ln, "capsule-as-body"):
            out.append(f"{path}:{ln}: capsule-as-body: the capsule is not the horse's body; use horse::reach() from "
                       "Foundation/HorseBody.h, or mark a real capsule query with `// lint-ok: capsule-as-body <why>`")
    return out


BODY_LITERAL_RE = re.compile(r"(?<![\w.])156(?:\.0*)?(?![\w.])")


def rule_body_literal(path: Path, text: str, code: str, lines: list[str]) -> list[str]:
    """#76, #79: the body's 156 cm reach was copied into four files and drifted from the sweep."""
    if path.name in ("HorseRules.h", "HorseBody.h"):
        return []
    out = []
    for m in BODY_LITERAL_RE.finditer(code):
        ln = line_of(code, m.start())
        if not allowed(lines, ln, "body-literal"):
            out.append(f"{path}:{ln}: body-literal: 156 is the horse's head-on reach; read horse::headOnReach() instead")
    return out


GAIT_LITERAL_RE = re.compile(r"(?<![\w.])(772|486\.67)(?:\.0*)?f?(?![\w.])")


def rule_gait_literal(path: Path, text: str, code: str, lines: list[str]) -> list[str]:
    """A copied gait speed silently stops matching when a designer retunes the gallop."""
    if path.name in ("HorseRules.h", "HorseGaits.h") or path.name.endswith("Tests.cpp"):
        return []
    out = []
    for m in GAIT_LITERAL_RE.finditer(code):
        ln = line_of(code, m.start())
        if not allowed(lines, ln, "gait-literal"):
            out.append(f"{path}:{ln}: gait-literal: {m.group(1)} is a gait speed; read horse::speed() or AHorseRunner::GaitSpeed()")
    return out


PRESS_RE = re.compile(r"\bJumpBuffer\s*\.\s*Consume\s*\(")


def rule_stale_ground_press(path: Path, text: str, code: str, lines: list[str]) -> list[str]:
    """A press sampled between a server correction and its replay was spent on ground the horse had left."""
    out = []
    for m in PRESS_RE.finditer(code):
        body = code[code.rfind("\n}", 0, m.start()) + 1:m.start()]
        ln = line_of(code, m.start())
        if "ReplayPendingCorrection()" not in body and not allowed(lines, ln, "stale-ground-press"):
            out.append(f"{path}:{ln}: stale-ground-press: call ReplayPendingCorrection() before reading whether the horse "
                       "is on the ground, or a correction can lose the press")
    return out


RAW_MOVE_RE = re.compile(r"(?:->|\.)\s*AllocateNewMove\s*\(")


def rule_raw_saved_move(path: Path, text: str, code: str, lines: list[str]) -> list[str]:
    """RepeatedPress failed now and then: a move straight from the allocator holds whatever was in memory."""
    out = []
    for m in RAW_MOVE_RE.finditer(code):
        ln = line_of(code, m.start())
        if not allowed(lines, ln, "raw-saved-move"):
            out.append(f"{path}:{ln}: raw-saved-move: AllocateNewMove() returns an uncleared move; call CreateSavedMove(), "
                       "as the engine does")
    return out


FPARSE_RE = re.compile(r"FParse::Value\s*\(")


def rule_fparse_separator(path: Path, text: str, code: str, lines: list[str]) -> list[str]:
    """#82: FParse::Value into an FString stops at the first comma unless told not to."""
    strings = set(re.findall(r"\bFString\s+(\w+)\s*[;=({]", code))
    out = []
    for m in FPARSE_RE.finditer(code):
        close = match_paren(code, m.end() - 1)
        args, depth, cur = [], 0, ""
        for ch in code[m.end():close]:
            if ch in "([{":
                depth += 1
            elif ch in ")]}":
                depth -= 1
            if ch == "," and depth == 0:
                args.append(cur.strip())
                cur = ""
            else:
                cur += ch
        args.append(cur.strip())
        var = re.sub(r"[*&\s]", "", args[2])
        if len(args) != 3 or var not in strings:
            continue
        # Only a value the code then splits on commas can lose its tail, so only that is flagged.
        after = text[close:close + 1200]
        if not re.search(rf"\b{re.escape(var)}\s*\.\s*(ParseIntoArray|Split)\s*\([^;]*TEXT\s*\(\s*\",\"", after):
            continue
        ln = line_of(code, m.start())
        if not allowed(lines, ln, "fparse-separator"):
            out.append(f"{path}:{ln}: fparse-separator: FParse::Value stops '{var}' at its first comma, but the code splits "
                       "it on commas; pass bShouldStopOnSeparator=false or use cmdline::value() from Foundation/CommandLine.h")
    return out


ASSET_RE = re.compile(r'"(/Game/[^"%]+)"')


def asset_exists(root: Path, ref: str) -> bool:
    package = ref.split(".")[0]
    base = root / "Content" / package[len("/Game/"):]
    return base.with_suffix(".uasset").exists() or base.with_suffix(".umap").exists() or base.is_dir()


def rule_assets(root: Path, path: Path, text: str) -> list[str]:
    """#74: a generator shipped without its meshes, so players silently saw the fallback."""
    out = []
    for m in ASSET_RE.finditer(text):
        if not asset_exists(root, m.group(1)):
            out.append(f"{path}:{line_of(text, m.start())}: missing-asset: {m.group(1)} is not in Content/")
    return out


def load_manifests(root: Path) -> dict[str, dict]:
    out = {}
    for p in sorted(root.glob("Tools/*/slice.json")):
        try:
            out[p.parent.name] = json.loads(p.read_text())
        except ValueError as e:
            out[p.parent.name] = {"_error": str(e)}
    return out


def rule_manifests(root: Path, sources: dict[Path, str]) -> list[str]:
    """Slices declare keys and probes in their own manifest, so nobody edits a shared list.

    `keys` are bound during play and must be unique across slices; `menuKeys` only act while that
    slice's own menu has focus; `reads` are keys a slice watches but does not own. Every EKeys:: a
    slice's code uses must appear in one of the three.
    """
    out = []
    manifests = load_manifests(root)
    classes = set()
    for text in sources.values():
        classes.update(re.findall(r"\bclass\s+(?:\w+_API\s+)?U(\w+)Feature\b", text))
    owner: dict[str, str] = {}
    for name, m in manifests.items():
        where = f"Tools/{name}/slice.json"
        if "_error" in m:
            out.append(f"{where}: manifest: invalid JSON: {m['_error']}")
            continue
        for key in m.get("keys", []):
            if key in owner and owner[key] != name:
                out.append(f"{where}: key-conflict: {key} is already bound during play by {owner[key]}")
            owner[key] = name
        for probe in m.get("probes", []):
            for feature in probe.get("features", []):
                if feature not in classes:
                    out.append(f"{where}: manifest: feature {feature} has no U{feature}Feature class")
            if probe.get("script") and not (root / probe["script"]).is_file():
                out.append(f"{where}: manifest: probe script {probe['script']} does not exist")
    for path, text in sources.items():
        parts = path.relative_to(root).parts
        if len(parts) < 4 or parts[2] != "Features":
            continue
        m = manifests.get(parts[3])
        if m is None or "_error" in m:
            continue
        declared = set(m.get("keys", [])) | set(m.get("menuKeys", [])) | set(m.get("reads", []))
        for key in sorted(set(re.findall(r"EKeys::(\w+)", strip_code(text)))):
            if key not in declared:
                out.append(f"{path.relative_to(root)}: undeclared-key: {parts[3]} uses EKeys::{key}; add it to keys, menuKeys or "
                           f"reads in Tools/{parts[3]}/slice.json")
    return out


RULE_NAMES = ["ue-log-unbraced", "capsule-as-body", "body-literal", "gait-literal", "fparse-separator", "manifest",
              "key-conflict", "undeclared-key", "raw-saved-move"]
RULES = [rule_ue_log_unbraced, rule_capsule_as_body, rule_body_literal, rule_gait_literal, rule_stale_ground_press, rule_raw_saved_move,
         rule_fparse_separator]
WARNINGS = ["missing-asset"]


def run(root: Path, include_warnings: bool = False) -> tuple[list[str], int]:
    sources: dict[Path, str] = {}
    for g in SOURCE_GLOBS:
        for p in root.glob(g):
            sources[p] = p.read_text(errors="replace")
    problems: list[str] = []
    for p, text in sorted(sources.items()):
        code = strip_code(text)
        lines = text.splitlines()
        relp = p.relative_to(root)
        for rule in RULES:
            problems += rule(relp, text, code, lines)
        if include_warnings:
            problems += rule_assets(root, relp, text)
    problems += rule_manifests(root, sources)
    return problems, len(sources)


def warnings(root: Path) -> list[str]:
    out = []
    for g in SOURCE_GLOBS:
        for p in root.glob(g):
            out += rule_assets(root, p.relative_to(root), p.read_text(errors="replace"))
    return out
