#!/usr/bin/env python3
"""Generate embedded message holder declarations and i18n tables.

Sources:
  catalog.json           stable C++ symbol -> dotted translation key
  locales/<lang>.json    language text keyed by the same dotted key
                         (en_us.json is the canonical English text)

Generated:
  TVPMessages.decl.h     tTJSMessageHolder declarations/definitions feed
  TVPMessages.i18n.inc   per-language constexpr string tables
"""

from __future__ import annotations

import argparse
import json
import re
import string
import sys
from pathlib import Path

KEY_RE = re.compile(r"^(err|log|ui)\.[a-z][a-z0-9_]*(\.[a-z0-9_]+)+$")
SYMBOL_RE = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")
LANG_RE = re.compile(r"^[a-z][a-z0-9_]*$")


def cpp_escape(text: str) -> str:
    return (
        text.replace("\\", "\\\\")
        .replace('"', '\\"')
        .replace("\r", "\\r")
        .replace("\n", "\\n")
        .replace("\t", "\\t")
    )


def cpp_string(text: str) -> str:
    return f'"{cpp_escape(text)}"'


def lang_var(code: str) -> str:
    parts = code.split("_")
    return "k" + "".join(part[:1].upper() + part[1:] for part in parts) + "Entries"


def fmt_arity(text: str) -> int:
    """Return max positional fmt index + 1; reject non-positional fields."""
    arity = 0
    try:
        parsed = string.Formatter().parse(text)
        for _, field_name, _format_spec, conversion in parsed:
            if field_name is None:
                continue
            if not field_name.isdigit():
                raise ValueError(
                    f"only positional fmt fields are allowed, got {{{field_name}}}"
                )
            if conversion:
                raise ValueError("fmt conversion is not supported")
            arity = max(arity, int(field_name) + 1)
    except ValueError as exc:
        raise ValueError(f"invalid fmt template {text!r}: {exc}") from exc
    return arity


def load_catalog(script_dir: Path) -> list[dict]:
    path = script_dir / "catalog.json"
    data = json.loads(path.read_text(encoding="utf-8"))
    messages = data.get("messages", [])
    if not messages:
        raise ValueError(f"no messages in {path}")

    seen_keys: set[str] = set()
    seen_symbols: set[str] = set()
    for item in messages:
        symbol = item.get("symbol", "")
        key = item.get("key", "")
        if not SYMBOL_RE.match(symbol):
            raise ValueError(f"invalid C++ symbol: {symbol!r}")
        if not KEY_RE.match(key):
            raise ValueError(f"invalid dotted key: {key!r}")
        if key in seen_keys:
            raise ValueError(f"duplicate key: {key}")
        if symbol in seen_symbols:
            raise ValueError(f"duplicate symbol: {symbol}")
        seen_keys.add(key)
        seen_symbols.add(symbol)
    return messages


def load_locale(path: Path, catalog_by_key: dict[str, dict]) -> dict:
    code = path.stem
    if not LANG_RE.match(code):
        raise ValueError(f"invalid locale filename: {path.name}")
    data = json.loads(path.read_text(encoding="utf-8"))
    language = data.get("language", code)
    if language != code:
        raise ValueError(
            f"{path.name}: language {language!r} does not match filename"
        )
    translated = data.get("messages", {})
    if not isinstance(translated, dict):
        raise ValueError(f"{path.name}: messages must be an object")
    for key, text in translated.items():
        if key not in catalog_by_key:
            raise ValueError(f"{path.name}: unknown key {key!r}")
        if not isinstance(text, str) or not text:
            raise ValueError(f"{path.name}: empty text for {key}")
    return {"code": code, "messages": translated}


def load_locales(script_dir: Path, catalog: list[dict]) -> list[dict]:
    catalog_by_key = {item["key"]: item for item in catalog}
    locale_dir = script_dir / "locales"
    locales = []
    if locale_dir.is_dir():
        for path in sorted(locale_dir.glob("*.json")):
            locales.append(load_locale(path, catalog_by_key))
    by_code = {locale["code"]: locale for locale in locales}
    if "en_us" not in by_code:
        raise ValueError("locales/en_us.json is required")

    english = by_code["en_us"]["messages"]
    missing_english = [
        item["key"] for item in catalog if item["key"] not in english
    ]
    if missing_english:
        raise ValueError(
            "locales/en_us.json is missing keys: " + ", ".join(missing_english[:5])
        )

    for item in catalog:
        item["text"] = english[item["key"]]
        item["arity"] = fmt_arity(item["text"])

    for locale in locales:
        for key, text in locale["messages"].items():
            arity = fmt_arity(text)
            if arity != catalog_by_key[key]["arity"]:
                raise ValueError(
                    f"{locale['code']}: {key} has arity {arity}, "
                    f"expected {catalog_by_key[key]['arity']}"
                )
        if locale["code"] == "en_us":
            continue
        missing_user_text = [
            item["key"]
            for item in catalog
            if item["key"].startswith(("err.", "ui."))
            and item["key"] not in locale["messages"]
        ]
        if missing_user_text:
            print(
                f"warning: {locale['code']}: {len(missing_user_text)} "
                "user-facing messages still fall back to English",
                file=sys.stderr,
            )
    return locales


def generate_decl(messages: list[dict]) -> str:
    lines = [
        "// Generated by create_messages.py from catalog.json + locales/en_us.json. Do not edit.",
        "#ifndef TVP_MESSAGES_DECL_H_",
        "#define TVP_MESSAGES_DECL_H_",
        "",
        "// Define TVP_MSG_DEFINE(symbol, key, text) before including this file.",
        "",
    ]
    for item in messages:
        lines.append(
            f'TVP_MSG_DEFINE({item["symbol"]}, "{item["key"]}", '
            f'"{cpp_escape(item["text"])}")'
        )
    lines += ["", "#endif", ""]
    return "\n".join(lines)


def generate_i18n(locales: list[dict]) -> str:
    lines = [
        "// Generated by create_messages.py. Do not edit.",
        "// Included from MsgI18n.cpp after MsgEntry/LangTable are declared.",
        "",
    ]

    def emit_table(var: str, entries: dict[str, str]) -> None:
        lines.append(f"constexpr MsgEntry {var}[] = {{")
        for key, text in sorted(entries.items()):
            lines.append(f"    {{ \"{key}\", {cpp_string(text)} }},")
        if not entries:
            # C++ does not allow zero-sized arrays; keep one sentinel entry and
            # use count 0 in the language table.
            lines.append('    { "", "" },')
        lines.append("};")
        lines.append("")

    by_code = {locale["code"]: locale for locale in locales}
    emit_table("kEnUsEntries", by_code["en_us"]["messages"])
    for locale in sorted(locales, key=lambda item: item["code"]):
        if locale["code"] == "en_us":
            continue
        emit_table(lang_var(locale["code"]), locale["messages"])

    ordered = [by_code["en_us"]] + [
        locale for locale in sorted(locales, key=lambda item: item["code"])
        if locale["code"] != "en_us"
    ]
    lines.append("constexpr LangTable kLangTables[] = {")
    for locale in ordered:
        var = "kEnUsEntries" if locale["code"] == "en_us" else lang_var(locale["code"])
        lines.append(
            f'    {{ "{locale["code"]}", {var}, {len(locale["messages"])} }},'
        )
    lines += ["};", ""]
    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--decl", required=True, help="output TVPMessages.decl.h")
    parser.add_argument("--i18n", required=True, help="output TVPMessages.i18n.inc")
    args = parser.parse_args()

    script_dir = Path(__file__).resolve().parent
    try:
        catalog = load_catalog(script_dir)
        locales = load_locales(script_dir, catalog)
    except (OSError, ValueError, json.JSONDecodeError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1

    decl_path = Path(args.decl).resolve()
    i18n_path = Path(args.i18n).resolve()
    decl_path.parent.mkdir(parents=True, exist_ok=True)
    i18n_path.parent.mkdir(parents=True, exist_ok=True)
    with decl_path.open("w", encoding="utf-8", newline="\n") as out:
        out.write(generate_decl(catalog))
    with i18n_path.open("w", encoding="utf-8", newline="\n") as out:
        out.write(generate_i18n(locales))

    print(
        f"create file: {decl_path} ({len(catalog)} messages); "
        f"{i18n_path} ({len(locales)} languages)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
