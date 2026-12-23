#!/usr/bin/env python3
"""Makes a data folder for the PC bench (bench/run.sh) from the user's own game files.

    bench_card.py FILES DATA [--whole]

FILES  a folder with the user's files, in any order and with or without a prefix of eight characters
       ("3ce546b6-DLCIndex.zip"): the APK, DLCIndex.zip, DLCIndex-v4_69_...zip, and the content packages (.zip).
DATA   gets game.apk, dlc/DLCIndex.zip, dlc/DLCIndex-v4_69_...zip and dlc/GROUP/NAME.zip, as on the Vita.

EA's index lists 1048 packages for the Vita, and the game wants all of them. So the index in DATA is cut down to the
packages that are in FILES (the game takes that; the index itself is not signed, the packages are). --whole keeps the
index as it is, for a FILES folder that has them all. Nothing in DATA may go into the project or anywhere else."""
import os, re, shutil, sys, zipfile

OURS = {"platform": ("all", "android"), "tier": ("all", "iphone", "25", "wav"), "language": ("all", "en")}


def field(package, name):
    m = re.search(r'\b%s="([^"]*)"' % name, package)
    return m[1] if m else ""


def file_of(package):
    return re.search(r'<FileName val="([^"]*)"', package)[1].replace(":", "/")


def for_vita(package):
    language = re.search(r'<Language val="([^"]*)"', package)
    return field(package, "platform") in OURS["platform"] and field(package, "tier") in OURS["tier"] and \
        (language[1] if language else "all") in OURS["language"]


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if len(args) != 2:
        sys.exit(__doc__)
    files, data = args
    found = {}
    for folder, _, names in os.walk(files):
        for n in names:
            found[re.sub(r"^[0-9a-f]{8}-", "", n)] = os.path.join(folder, n)

    apk = next((p for n, p in found.items() if n.lower().endswith(".apk")), None)
    master = found.get("DLCIndex.zip")
    index = next((n for n in sorted(found) if n.startswith("DLCIndex-v4_69")), None)
    if not (apk and master and index):
        sys.exit("needed: an .apk, DLCIndex.zip and a DLCIndex-v4_69_...zip")
    os.makedirs(os.path.join(data, "dlc"), exist_ok=True)
    shutil.copy(apk, os.path.join(data, "game.apk"))
    shutil.copy(master, os.path.join(data, "dlc", "DLCIndex.zip"))

    z = zipfile.ZipFile(found[index])
    name = z.namelist()[0]
    xml = z.read(name).decode("utf-8")
    packages = {file_of(p): p for p in re.findall(r"<Package .*?</Package>", xml, re.S) if for_vita(p)}
    have = set()
    for f in packages:
        path = found.get(os.path.basename(f))
        if not path:
            continue
        try:
            damaged = zipfile.ZipFile(path).testzip()
        except zipfile.BadZipFile:
            damaged = "all of it"
        if damaged:
            print("damaged, left out:", f)
            continue
        target = os.path.join(data, "dlc", f)
        os.makedirs(os.path.dirname(target), exist_ok=True)
        shutil.copy(path, target)
        have.add(f)

    # The packages of a first start are listed a second time, in two lists of their own
    first = []
    for part in ("InitialPackages", "TutorialPackages"):
        m = re.search(r"<%s>(.*?)</%s>" % (part, part), xml, re.S)
        first += [file_of(p) for p in re.findall(r"<Package .*?</Package>", m[1], re.S) if for_vita(p)] if m else []
    if "--whole" not in sys.argv:
        xml = re.sub(r"<Package .*?</Package>\s*", lambda m: m[0] if file_of(m[0]) in have else "", xml, flags=re.S)
    with zipfile.ZipFile(os.path.join(data, "dlc", index), "w", zipfile.ZIP_DEFLATED) as out:
        out.writestr(name, xml)

    print("%d of the %d packages the game uses on the Vita" % (len(have), len(packages)))
    missing = [f for f in dict.fromkeys(first) if f not in have]
    print("all %d packages of a first start are there" % len(dict.fromkeys(first)) if not missing else
          "missing for a first start:\n  " + "\n  ".join(missing))


main()
