#!/usr/bin/env python3
"""make_init_meta.py APK OUT [KEY=VALUE ...]

Writes the text Android hands the game's ScorpioJNI.init: one "key=value" line per <meta-data> entry
of the APK manifest's <application> (ScorpioJNI.start() builds it from ApplicationInfo.metaData: a value
that names a string resource is that string; android:resource entries hold a resource number).
KEY=VALUE arguments replace or add entries (e.g. to point the game at the built-in server).
For the bench; the Vita app does the same itself from the APK. The output is game data: never commit it.
Needs androguard (pip install androguard)."""
import sys
from loguru import logger
logger.remove()
from androguard.core.apk import APK

A = '{http://schemas.android.com/apk/res/android}'

def java_float(text):
    v = float(text)
    if v == int(v) and abs(v) < 1e7:
        return f"{v:.1f}"
    return repr(v).replace('e+', 'E')

def main():
    apk = APK(sys.argv[1])
    res = apk.get_android_resources()
    app = apk.get_android_manifest_xml().find('application')
    entries = []
    for md in app.findall('meta-data'):
        name, value, resource = md.get(A + 'name'), md.get(A + 'value'), md.get(A + 'resource')
        if value is None:
            value = str(int(resource[1:], 16)) if resource and resource.startswith('@') else ''
        elif value.startswith('@') and len(value) == 9:
            rid = int(value[1:], 16)
            try:
                value = res.get_resolved_res_configs(rid)[0][1]
            except Exception:
                value = str(rid)
        elif value.count('.') == 1 and value.replace('.', '').replace('-', '').isdigit():
            value = java_float(value)
        entries.append((name, value))
    for kv in sys.argv[3:]:
        k, v = kv.split('=', 1)
        entries = [(n, x) for n, x in entries if n != k] + [(k, v)]
    with open(sys.argv[2], 'w', newline='\n') as f:
        for n, v in entries:
            f.write(f"{n}={v}\n")
    print(f"{len(entries)} entries written to {sys.argv[2]}")

main()
