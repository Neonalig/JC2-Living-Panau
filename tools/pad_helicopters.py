"""Write src/PadHelicopters.inc from the installed game archives and the JC2MapViewer settlement table.

Lists the military base pad attack helicopters: CSpawnSet objects with a v060 or v061 attack helicopter whose
disable_event is the helicopter's own ::disable.spawn, within 600 m of a military base. Each pad takes the faction
of the nearest stronghold, as the stronghold claim spawns use.

Usage: python tools/pad_helicopters.py "<Just Cause 2 folder>" [Settlements.xml]
"""
from pathlib import Path
import math
import struct
import sys
import xml.etree.ElementTree as ElementTree
import zlib

ROOT = Path(__file__).resolve().parents[1]
SETTLEMENTS = ROOT.parent / "Panau Map Tools/data/JC2MapViewer/Settlements.xml"
BASE_RANGE = 600.0
# Faction numbers used by the stronghold claim spawns in fNsNN.base.nl.blo.
FACTIONS = {"reapers": 1, "roaches": 2, "ular_boys": 3}


def rot(x, k):
    return ((x << k) | (x >> (32 - k))) & 0xFFFFFFFF


def name_hash(text):
    """Jenkins lookup3 hashlittle with seed 0, the hash JC2 uses for property names."""
    data = text.encode()
    a = b = c = (0xDEADBEEF + len(data)) & 0xFFFFFFFF

    def word(i):
        return sum(data[i + j] << (8 * j) for j in range(4) if i + j < len(data))

    at, left = 0, len(data)
    while left > 12:
        a = (a + word(at)) & 0xFFFFFFFF
        b = (b + word(at + 4)) & 0xFFFFFFFF
        c = (c + word(at + 8)) & 0xFFFFFFFF
        a = (a - c) & 0xFFFFFFFF; a ^= rot(c, 4); c = (c + b) & 0xFFFFFFFF
        b = (b - a) & 0xFFFFFFFF; b ^= rot(a, 6); a = (a + c) & 0xFFFFFFFF
        c = (c - b) & 0xFFFFFFFF; c ^= rot(b, 8); b = (b + a) & 0xFFFFFFFF
        a = (a - c) & 0xFFFFFFFF; a ^= rot(c, 16); c = (c + b) & 0xFFFFFFFF
        b = (b - a) & 0xFFFFFFFF; b ^= rot(a, 19); a = (a + c) & 0xFFFFFFFF
        c = (c - b) & 0xFFFFFFFF; c ^= rot(b, 4); b = (b + a) & 0xFFFFFFFF
        left -= 12
        at += 12
    if not left:
        return c
    a = (a + word(at)) & 0xFFFFFFFF
    b = (b + word(at + 4)) & 0xFFFFFFFF
    c = (c + word(at + 8)) & 0xFFFFFFFF
    c ^= b; c = (c - rot(b, 14)) & 0xFFFFFFFF
    a ^= c; a = (a - rot(c, 11)) & 0xFFFFFFFF
    b ^= a; b = (b - rot(a, 25)) & 0xFFFFFFFF
    c ^= b; c = (c - rot(b, 16)) & 0xFFFFFFFF
    a ^= c; a = (a - rot(c, 4)) & 0xFFFFFFFF
    b ^= a; b = (b - rot(a, 14)) & 0xFFFFFFFF
    c ^= b; c = (c - rot(b, 24)) & 0xFFFFFFFF
    return c


CLASS = 0x1473B179
TRANSFORM = 0x6CA6D4B9
VEHICLE_FILE = 0xFA726895
DISABLE_EVENT = name_hash("disable_event")
SPAWN_EVENT = 0x7A7D0F4B
SIZES = {1: 4, 2: 4, 4: 8, 5: 12, 6: 16, 7: 36, 8: 48}


def node(data, at):
    """Parses one property container of a .blo file."""
    result = []
    count = data[at]
    at += 1
    for _ in range(count):
        kind, entries = struct.unpack_from("<HH", data, at)
        at += 4
        if kind == 3:
            at += entries
            continue
        if not 1 <= kind <= 5:
            raise ValueError("unknown section kind")
        for _ in range(entries):
            if kind <= 2:
                length = struct.unpack_from("<I", data, at)[0]
                key = data[at + 4:at + 4 + length].decode("latin1")
                at += 4 + length
            else:
                key = struct.unpack_from("<I", data, at)[0]
                at += 4
            if kind in (1, 4):
                child, at = node(data, at)
                result.append((key, "node", child))
                continue
            value_type = data[at]
            at += 1
            if value_type == 3:
                length = struct.unpack_from("<H", data, at)[0]
                value = data[at + 2:at + 2 + length]
                at += 2 + length
            elif value_type in (9, 10):
                length = struct.unpack_from("<I", data, at)[0]
                value = data[at + 4:at + 4 + 4 * length]
                at += 4 + 4 * length
            else:
                value = data[at:at + SIZES[value_type]]
                at += SIZES[value_type]
            result.append((key, value_type, value))
    return result, at


def objects(data):
    at = 0
    while at < len(data):
        root, at = node(data, at)
        yield from walk(root)


def walk(entries):
    yield entries
    for _, kind, value in entries:
        if kind == "node":
            yield from walk(value)


def value(entries, key):
    return next((v for k, kind, v in entries if k == key and kind != "node"), None)


def archive_files(game):
    for table in sorted(game.glob("archives_win32/*.tab")) + sorted(game.glob("DLC/*.tab")):
        data = table.read_bytes()
        if (len(data) - 4) % 12:
            continue
        with table.with_suffix(".arc").open("rb") as archive:
            for _, offset, length in struct.iter_unpack("<III", data[4:]):
                archive.seek(offset)
                content = archive.read(length)
                if content[:1] == b"\x78":
                    try:
                        content = zlib.decompress(content)
                    except zlib.error:
                        pass
                yield content


def blo_files(game):
    for content in archive_files(game):
        if content[4:8] != b"SARC":
            continue
        directory = struct.unpack_from("<I", content, 12)[0]
        at = 16
        while at + 4 <= 16 + directory:
            length = struct.unpack_from("<I", content, at)[0]
            if not length:
                break
            name = content[at + 4:at + 4 + length].rstrip(b"\0").decode("latin1")
            offset, size = struct.unpack_from("<II", content, at + 4 + length)
            at += 12 + length
            if name.lower().endswith(".blo"):
                yield name, content[offset:offset + size]


def pads(game):
    found = {}
    for name, data in blo_files(game):
        try:
            entries = list(objects(data))
        except (ValueError, KeyError, IndexError, struct.error):
            continue
        for item in entries:
            if value(item, CLASS) != b"CSpawnSet" or value(item, SPAWN_EVENT) is not None:
                continue
            disable = (value(item, DISABLE_EVENT) or b"").decode("latin1")
            if not disable.endswith("::disable.spawn"):
                continue
            model = next((value(child, VEHICLE_FILE) for child in walk(item) if value(child, CLASS) == b"CVehicleComponent"), None)
            if not model or b"attackheli" not in model:
                continue
            x, y, z = struct.unpack("<12f", value(item, TRANSFORM))[9:12]
            found[(round(x, 1), round(y, 1), round(z, 1))] = (name, model.decode("latin1").split("\\")[-1])
    return found


def main():
    game = Path(sys.argv[1])
    source = Path(sys.argv[2]) if len(sys.argv) > 2 else SETTLEMENTS
    nodes = list(ElementTree.parse(source).getroot().iter("settlement"))
    # Map viewer coordinates are world X and Z plus 16384.
    bases = [(float(n.get("x")) - 16384, float(n.get("y")) - 16384, n.get("text").strip()) for n in nodes
             if n.get("type") == "military_base"]
    strongholds = [(float(n.get("x")) - 16384, float(n.get("y")) - 16384, FACTIONS[n.get("faction")]) for n in nodes
                   if n.get("type") == "stronghold"]
    if len(bases) != 86 or len(strongholds) != 9:
        raise ValueError("Unexpected settlement table")
    rows = []
    for (x, y, z), (file, model) in sorted(pads(game).items()):
        distance, base = min((math.hypot(x - bx, z - bz), (bx, bz, name)) for bx, bz, name in bases)
        if distance > BASE_RANGE:
            continue
        faction = min((math.hypot(x - sx, z - sz), f) for sx, sz, f in strongholds)[1]
        if any(c in base[2] for c in '"\\'):
            raise ValueError("Unexpected character in a base name")
        rows.append(f'    {{{x:.1f}f, {y:.1f}f, {z:.1f}f, {base[0]:.1f}f, {base[1]:.1f}f, {faction}, "{base[2]}"}},'
                    f' // {file}, {model}\n')
    output = ROOT / "src/PadHelicopters.inc"
    output.write_text("// Generated by tools/pad_helicopters.py from the game archives and JC2MapViewer Settlements.xml. "
                      "Do not edit.\n// PadHelicopter: pad X, Y, Z, base X, Z, faction, base name.\n"
                      "constexpr PadHelicopter padHelicopters[]{\n" + "".join(rows) + "};\n", encoding="ascii")
    print(output, len(rows))


if __name__ == "__main__":
    main()
