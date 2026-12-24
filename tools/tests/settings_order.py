# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""KhdaysSwitchSettings' fields (switch_sys.h) against the by-position initializer (profile_switch.c), whose entries
each start with a comment naming their field: one out of step gives every later setting another's value, silently.
    tools/tests/settings_order.py <root>"""
import re
import sys

root = sys.argv[1]
head = open(root + "/port/host/switch/include/switch_sys.h").read()
prof = open(root + "/port/host/switch/profile_switch.c").read()
end = head.index("} KhdaysSwitchSettings;")
body = head[head.rindex("typedef struct", 0, end):end]
body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
fields = []
for decl in re.findall(r"(?:int|float|double|unsigned|uint32_t|char)\s+([^;{}]+);", body):
    fields += [re.match(r"\s*\**(\w+)", d).group(1) for d in decl.split(",")]
start = re.search(r"\bsettings = \{", prof).end()
init = prof[start:prof.index("\n};", start)]
values = re.findall(r"^    ([^\s/*][^,\n]*),[ \t]*(?:/\*\s*(\w+)\s*[:,(])?", init, flags=re.M)
print("settings_order: %d fields, %d values" % (len(fields), len(values)))
bad = len(fields) != len(values)
for at, (field, (value, name)) in enumerate(zip(fields, values)):
    if name and name != field and name in fields:
        print("settings_order: place %d is %s in the struct, %s in the initializer" % (at, field, name))
        bad = True
        break
sys.exit(1 if bad else 0)
