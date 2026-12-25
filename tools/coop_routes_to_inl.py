#!/usr/bin/env python3
"""ModSDK/CryGame/Coop/routes/*.txt (test driver steps per level) -> CoopRouteData.inl."""
import glob, os
here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "ModSDK", "CryGame", "Coop")
out = ["// Made by tools/coop_routes_to_inl.py from routes/*.txt: edit those."]
for f in sorted(glob.glob(os.path.join(here, "routes", "*.txt"))):
    out.append('\t{ "%s",' % os.path.splitext(os.path.basename(f))[0])
    for line in open(f):
        line = line.strip()
        if line and not line.startswith("#"):
            out.append('\t\t"%s\\n"' % line.replace("\\", "\\\\").replace('"', '\\"'))
    out[-1] += " },"
open(os.path.join(here, "CoopRouteData.inl"), "w").write("\n".join(out) + "\n")
