#!/usr/bin/env python3
"""Turns ModSDK/CryGame/Coop/CoopLevel.lua into CoopLevelLua.inl: the Lua as C
string pieces (MSVC limits one string literal to about 16 KB), comment lines
and indentation removed. Run after editing the .lua:
    python3 tools/coop_lua_to_inl.py
"""
import os
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "ModSDK", "CryGame", "Coop")
src = os.path.join(root, "CoopLevel.lua")
dst = os.path.join(root, "CoopLevelLua.inl")
lines = []
for line in open(src, encoding="utf-8"):
    s = line.strip()
    if not s or s.startswith("--"):
        continue
    lines.append(s)
pieces, cur = [], ""
for s in lines:
    if len(cur) + len(s) > 12000:
        pieces.append(cur)
        cur = ""
    cur += s + "\n"
pieces.append(cur)
def esc(t):
    return t.replace("\\", "\\\\").replace("\"", "\\\"").replace("\n", "\\n")
out = ["// Made by tools/coop_lua_to_inl.py from CoopLevel.lua - edit the .lua, not this file.",
       "static const char *s_coopLevelLua[] =", "{"]
for p in pieces:
    out.append("\t\"" + esc(p) + "\",")
out.append("};")
open(dst, "w", encoding="utf-8", newline="\n").write("\n".join(out) + "\n")
print("%s: %d lines, %d pieces" % (dst, len(lines), len(pieces)))
