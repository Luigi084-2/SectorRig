#!/usr/bin/env python3
"""Translations of SectorRig: Qt Linguist .ts files kept in step with the source code.

    python3 tools/i18n/ts_tool.py update    add the new texts of the code to every translations/*.ts
                                             (empty, "unfinished"), remove the texts the code no longer has
    python3 tools/i18n/ts_tool.py check     fails (code 1) when a .ts file is not in step with the code, or when
                                             a translation lost a placeholder (%1...) or a tag (<b>...);
                                             reports how much of each language is translated
    python3 tools/i18n/ts_tool.py new xx    creates translations/sectorrig_xx.ts (a new language)

No Qt tool is needed (lupdate does the same job; both write files Qt Linguist and Weblate read).
Rules of the code, checked here: texts are marked with tr("...") or QT_TR_NOOP("...") in src/**/*.cpp, and the
context of a file is the class named like the file (MainWindow.cpp -> MainWindow), declared with Q_OBJECT or
Q_DECLARE_TR_FUNCTIONS outside any namespace.
"""
import glob
import os
import re
import sys
import xml.etree.ElementTree as ET
from xml.sax.saxutils import escape

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(ROOT, "src")
TS_DIR = os.path.join(ROOT, "translations")

STRING = r'"(?:[^"\\\n]|\\.)*"'
CALL = re.compile(r'\b(tr|QT_TR_NOOP)\(\s*((?:' + STRING + r'\s*)+)(?:,\s*(' + STRING + r'|nullptr))?')
PLACEHOLDER = re.compile(r"%(\d)")
TAG = re.compile(r"</?([a-zA-Z]+)[^>]*>")


def strip_comments(code):
    """C++ code without its comments (strings kept as they are)."""
    out, i, n = [], 0, len(code)
    while i < n:
        c = code[i]
        if c == '"' or c == "'":
            q = c
            j = i + 1
            while j < n and code[j] != q:
                j += 2 if code[j] == "\\" else 1
            out.append(code[i:j + 1])
            i = j + 1
        elif code.startswith("//", i):
            j = code.find("\n", i)
            i = n if j < 0 else j
        elif code.startswith("/*", i):
            j = code.find("*/", i + 2)
            i = n if j < 0 else j + 2
        else:
            out.append(c)
            i += 1
    return "".join(out)


def unescape(literals):
    """Value of adjacent C++ string literals."""
    text = "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', literals))
    repl = {"n": "\n", "t": "\t", '"': '"', "\\": "\\", "'": "'", "r": "\r"}
    return re.sub(r"\\(.)", lambda m: repl.get(m.group(1), m.group(1)), text)


def extract():
    """{context: [(source, disambiguation), ...]} in order of appearance; error list."""
    contexts, errors = {}, []
    for path in sorted(glob.glob(os.path.join(SRC, "**", "*.cpp"), recursive=True)):
        code = strip_comments(open(path, encoding="utf-8").read())
        calls = list(CALL.finditer(code))
        if not calls:
            continue
        ctx = os.path.splitext(os.path.basename(path))[0]
        header = os.path.splitext(path)[0] + ".h"
        decl = open(header, encoding="utf-8").read() if os.path.exists(header) else ""
        if not re.search(r"\bclass\s+" + re.escape(ctx) + r"\b[^;]*?\{[^}]*?(Q_OBJECT|Q_DECLARE_TR_FUNCTIONS)", decl, re.S):
            errors.append(f"{os.path.relpath(path, ROOT)}: tr() used, but {os.path.basename(header)} does not declare "
                          f"class {ctx} with Q_OBJECT or Q_DECLARE_TR_FUNCTIONS")
            continue
        if re.search(r"\bnamespace\s+\w+[^;{]*\{[^}]*\bclass\s+" + re.escape(ctx) + r"\b", decl, re.S):
            errors.append(f"{os.path.relpath(path, ROOT)}: class {ctx} must be outside any namespace (translation context)")
        msgs = contexts.setdefault(ctx, [])
        for m in calls:
            src = unescape(m.group(2))
            dis = unescape(m.group(3)) if m.group(3) and m.group(3) != "nullptr" else ""
            if (src, dis) not in msgs:
                msgs.append((src, dis))
    return contexts, errors


def read_ts(path):
    """language, {(context, source, disambiguation): (translation, type)}"""
    root = ET.parse(path).getroot()
    lang = root.get("language", "")
    data = {}
    for c in root.findall("context"):
        name = c.findtext("name", "")
        for m in c.findall("message"):
            tr = m.find("translation")
            text = (tr.text or "") if tr is not None else ""
            kind = tr.get("type", "") if tr is not None else "unfinished"
            data[(name, m.findtext("source", ""), m.findtext("comment", "") or "")] = (text, kind)
    return lang, data


def write_ts(path, lang, contexts, data):
    out = ['<?xml version="1.0" encoding="utf-8"?>', "<!DOCTYPE TS>", f'<TS version="2.1" language="{lang}" sourcelanguage="en">']
    for ctx in sorted(contexts):
        out.append("<context>")
        out.append(f"    <name>{escape(ctx)}</name>")
        for src, dis in contexts[ctx]:
            text, kind = data.get((ctx, src, dis), ("", "unfinished"))
            if not text:
                kind = "unfinished"
            out.append("    <message>")
            out.append(f"        <source>{escape(src)}</source>")
            if dis:
                out.append(f"        <comment>{escape(dis)}</comment>")
            attr = f' type="{kind}"' if kind in ("unfinished",) else ""
            out.append(f"        <translation{attr}>{escape(text)}</translation>")
            out.append("    </message>")
        out.append("</context>")
    out.append("</TS>")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(out) + "\n")


def problems_of(src, text):
    """Translation errors that break the program: placeholders or tags lost or added."""
    errs = []
    if sorted(set(PLACEHOLDER.findall(src))) != sorted(set(PLACEHOLDER.findall(text))):
        errs.append("placeholders %1, %2... differ")
    if sorted(TAG.findall(src)) != sorted(TAG.findall(text)):
        errs.append("tags <...> differ")
    return errs


def ts_files():
    return sorted(glob.glob(os.path.join(TS_DIR, "sectorrig_*.ts")))


def cmd_update():
    contexts, errors = extract()
    for e in errors:
        print("ERROR:", e)
    if errors:
        return 1
    total = sum(len(v) for v in contexts.values())
    for path in ts_files():
        lang, data = read_ts(path)
        write_ts(path, lang, contexts, data)
        done = sum(1 for ctx in contexts for s, d in contexts[ctx] if data.get((ctx, s, d), ("", ""))[0] and data[(ctx, s, d)][1] == "")
        print(f"{os.path.basename(path)}: {done}/{total} translated")
    return 0


def cmd_check():
    contexts, errors = extract()
    for e in errors:
        print("ERROR:", e)
    wanted = {(ctx, s, d) for ctx in contexts for s, d in contexts[ctx]}
    bad = bool(errors)
    for path in ts_files():
        name = os.path.basename(path)
        lang, data = read_ts(path)
        missing = wanted - set(data)
        extra = set(data) - wanted
        for k in sorted(missing):
            print(f"ERROR: {name}: missing [{k[0]}] {k[1]!r} (run: python3 tools/i18n/ts_tool.py update)")
        for k in sorted(extra):
            print(f"ERROR: {name}: no longer in the code [{k[0]}] {k[1]!r} (run: python3 tools/i18n/ts_tool.py update)")
        bad |= bool(missing or extra)
        done = 0
        for k in wanted & set(data):
            text, kind = data[k]
            if not text or kind:
                continue
            done += 1
            for p in problems_of(k[1], text):
                print(f"ERROR: {name}: [{k[0]}] {k[1]!r}: {p}: {text!r}")
                bad = True
        print(f"{name} ({lang}): {done}/{len(wanted)} translated")
    return 1 if bad else 0


def cmd_new(code):
    path = os.path.join(TS_DIR, f"sectorrig_{code}.ts")
    if os.path.exists(path):
        print(f"{path} already exists")
        return 1
    contexts, errors = extract()
    if errors:
        for e in errors:
            print("ERROR:", e)
        return 1
    write_ts(path, code, contexts, {})
    print(f"Created {os.path.relpath(path, ROOT)}: add the language to src/core/Languages.cpp and src/resources/resources.qrc")
    return 0


def main(argv):
    if len(argv) >= 2 and argv[1] == "update":
        return cmd_update()
    if len(argv) >= 2 and argv[1] == "check":
        return cmd_check()
    if len(argv) >= 3 and argv[1] == "new":
        return cmd_new(argv[2])
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
