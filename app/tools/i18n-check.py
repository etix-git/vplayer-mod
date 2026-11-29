#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The translations (i18n/<tag>.json) against the strings the code asks for.

Keys come from tr("..."), trn("one", "other", n) and N_("...") (a table entry translated where it is
shown) in the app's *.cpp/*.hpp. Adjacent literals are joined, as the compiler joins them.

  tools/i18n-check.py            check every catalog: a key the code no longer has, a {placeholder}
                                 that differs from the English text, or missing plural forms fail;
                                 untranslated keys are listed (they show in English)
  tools/i18n-check.py --strict   untranslated keys fail too
  tools/i18n-check.py --list     the keys, one JSON object {"key": "", ...} (plurals: {"one","other"})
  tools/i18n-check.py --missing TAG   the keys TAG lacks, as --list prints them
"""
import json
import pathlib
import re
import sys

APP = pathlib.Path(__file__).resolve().parent.parent
# CLDR integer plural categories the catalogs must give, per language ("other" alone otherwise).
PLURALS = {
    "ru": {"one", "few", "many"}, "uk": {"one", "few", "many"}, "sr": {"one", "few", "other"},
    "fr": {"one", "other"}, "de": {"one", "other"}, "es": {"one", "other"},
}
PLACEHOLDER = re.compile(r"\{[A-Za-z_][A-Za-z0-9_]*\}")
ESCAPES = {"n": "\n", "t": "\t", '"': '"', "'": "'", "\\": "\\", "?": "?", "0": "\0"}


def tokens(text):
    """Identifiers, punctuation and string literals (decoded); comments and char literals skipped."""
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("//", i):
            i = text.find("\n", i)
            i = n if i < 0 else i
        elif text.startswith("/*", i):
            i = text.find("*/", i + 2) + 2
        elif c == 'R' and text.startswith('R"', i):
            d = text.index("(", i + 2)
            delim = ")" + text[i + 2:d] + '"'
            end = text.index(delim, d)
            yield ("str", text[d + 1:end])
            i = end + len(delim)
        elif c == '"':
            j, out = i + 1, []
            while text[j] != '"':
                if text[j] == "\\":
                    nxt = text[j + 1]
                    if nxt == "x":
                        m = re.match(r"[0-9a-fA-F]+", text[j + 2:])
                        out.append(chr(int(m.group(0), 16)))
                        j += 2 + len(m.group(0))
                        continue
                    out.append(ESCAPES.get(nxt, nxt))
                    j += 2
                else:
                    out.append(text[j])
                    j += 1
            yield ("str", "".join(out))
            i = j + 1
        elif c == "'":
            j = i + 1
            while text[j] != "'":
                j += 2 if text[j] == "\\" else 1
            i = j + 1
        elif c.isdigit():  # numbers, with ' digit separators
            m = re.match(r"[0-9][0-9A-Za-z_.']*", text[i:])
            i += len(m.group(0))
        elif c.isalpha() or c == "_":
            m = re.match(r"[A-Za-z_0-9]+", text[i:])
            yield ("id", m.group(0))
            i += len(m.group(0))
        elif c.isspace():
            i += 1
        else:
            yield ("p", c)
            i += 1


def literal(toks, k):
    """Joined adjacent literals at toks[k:], and the index after them; None if there is none."""
    parts = []
    while k < len(toks) and toks[k][0] == "str":
        parts.append(toks[k][1])
        k += 1
    return ("".join(parts) if parts else None), k


def code_keys():
    """{key: None} for tr/N_, {one: other} for trn; and where each was seen."""
    singles, plurals, where = {}, {}, {}
    files = sorted(p for p in APP.rglob("*.[ch]pp") if "build" not in p.relative_to(APP).parts
                   and "tests" not in p.relative_to(APP).parts)
    for path in files:
        toks = list(tokens(path.read_text(encoding="utf-8")))
        for k, (kind, val) in enumerate(toks):
            if kind != "id" or val not in ("tr", "trn", "N_"):
                continue
            prev = toks[k - 1] if k else ("p", "")
            # A declaration ("std::string tr("), or another class's tr(); not "return tr(".
            if (prev[0] == "id" and prev[1] not in ("return", "case", "else", "throw")) or prev[1] in (".", ">"):
                continue
            if k + 1 >= len(toks) or toks[k + 1] != ("p", "("):
                continue
            first, j = literal(toks, k + 2)
            if first is None:
                continue  # tr(variable): the key is an N_() entry elsewhere
            rel = str(path.relative_to(APP))
            if val == "trn":
                if toks[j] != ("p", ","):
                    continue
                other, _ = literal(toks, j + 1)
                if other is None:
                    continue
                plurals[first] = other
            else:
                singles[first] = None
            where.setdefault(first, rel)
    return singles, plurals, where


def main(argv):
    singles, plurals, where = code_keys()
    if "--list" in argv or "--missing" in argv:
        tag = argv[argv.index("--missing") + 1] if "--missing" in argv else None
        have = json.loads((APP / "i18n" / f"{tag}.json").read_text(encoding="utf-8")) if tag else {}
        out = {k: "" for k in singles if k not in have}
        out.update({k: {"one": k, "other": v} for k, v in plurals.items() if k not in have})
        print(json.dumps(out, ensure_ascii=False, indent=1))
        return 0
    strict = "--strict" in argv
    failed = False
    print(f"{len(singles)} strings, {len(plurals)} plurals in the code")
    for path in sorted((APP / "i18n").glob("*.json")):
        tag = path.stem
        lang = tag.split("-")[0]
        try:
            cat = json.loads(path.read_text(encoding="utf-8"))
        except json.JSONDecodeError as e:
            print(f"{path.name}: not JSON: {e}")
            failed = True
            continue
        errors, missing = [], []
        for key, val in cat.items():
            if key in singles:
                if not isinstance(val, str):
                    errors.append(f"{key!r}: a plain string expected")
                elif set(PLACEHOLDER.findall(val)) != set(PLACEHOLDER.findall(key)):
                    errors.append(f"{key!r}: placeholders differ: {val!r}")
            elif key in plurals:
                if not isinstance(val, dict):
                    errors.append(f"{key!r}: plural forms expected")
                    continue
                need = PLURALS.get(lang, {"other"})
                if need - set(val):
                    errors.append(f"{key!r}: missing forms {sorted(need - set(val))}")
                want = set(PLACEHOLDER.findall(key)) | set(PLACEHOLDER.findall(plurals[key]))
                for form, text in val.items():
                    if set(PLACEHOLDER.findall(text)) - want:
                        errors.append(f"{key!r} [{form}]: unknown placeholder in {text!r}")
            else:
                errors.append(f"{key!r}: not in the code (stale)")
        missing = [k for k in list(singles) + list(plurals) if k not in cat]
        print(f"{path.name}: {len(cat)} entries, {len(missing)} untranslated, {len(errors)} errors")
        for e in errors:
            print(f"  error: {e}")
        for k in missing:
            print(f"  untranslated: {k!r} ({where[k]})")
        failed = failed or bool(errors) or (strict and bool(missing))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
