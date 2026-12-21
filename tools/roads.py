"""Write src/Roads.inc from the road splines in the installed game archives.

Reads every CRoadObject from the world .blo files, keeps the valid car roads (road_type 0 and 8), turns each spline
into a polyline, splits roads where side roads end at them, bridges wide junctions and links road ends that
meet. Living Panau's far traffic drives on the result.

Each road spline is a list of (x, y, z, tension) nodes in the object's frame. The first and last nodes only shape the
curve: the road runs from the second node to the second last, and a road's outer nodes repeat its neighbours' inner
ones so the curve stays smooth across a join. Between nodes the curve is a cubic Hermite with tangent
tension * (next - previous); 0.5 is Catmull-Rom.

Usage: python tools/roads.py "<Just Cause 2 folder>"
"""
from pathlib import Path
import math
import struct
import sys

from pad_helicopters import CLASS, TRANSFORM, blo_files, name_hash, objects, value

ROOT = Path(__file__).resolve().parents[1]
ROAD_TYPE = name_hash("road_type")
SIZE = name_hash("size")
SPEED_LIMIT = name_hash("speed_limit")
VALID = name_hash("valid")
SPLINE = name_hash("spline")
# road_type 0 is the rural network, 8 the city streets and bridges. 5 runs along the delta rivers and 7 covers
# runways and service roads; 1, 3 and 4 are mission roads.
CAR_ROADS = (0, 8)
STEP = 5.0         # m between curve samples before simplifying
TOLERANCE = 0.75   # m the polyline may stray from the curve
JOIN = 3.0         # m between road ends that join
SNAP = 16.0        # m from a road end to the side or end of another road it ends at
BRIDGE = 30.0      # m across a junction between road ends of separate groups
RISE = 4.0         # m of height difference allowed at a join or a snap
TWIN = (6.0, 30.0) # m between the carriageways of a divided highway
XZ_SCALE, Y_SCALE = 2, 4  # stored units per metre


def int_value(entries, key):
    data = value(entries, key)
    return struct.unpack("<i", data)[0] if data and len(data) == 4 else None


def road_class(size, speed_limit):
    """0 minor, 1 main, 2 highway."""
    if speed_limit == 4 or size >= 3:
        return 2
    return 1 if size == 2 else 0


def collect(game):
    """Yields (class, nodes) for each car road, nodes in world space as (x, y, z, tension)."""
    for _, data in blo_files(game):
        if b"CRoadObject" not in data:
            continue
        try:
            entries = list(objects(data))
        except (ValueError, KeyError, IndexError, struct.error):
            continue
        for item in entries:
            if value(item, CLASS) != b"CRoadObject" or int_value(item, VALID) != 1:
                continue
            if int_value(item, ROAD_TYPE) not in CAR_ROADS:
                continue
            spline = value(item, SPLINE)
            if not spline or len(spline) < 64:
                continue
            m = struct.unpack("<12f", value(item, TRANSFORM))
            nodes = []
            for at in range(0, len(spline), 16):
                x, y, z, tension = struct.unpack_from("<4f", spline, at)
                nodes.append((x * m[0] + y * m[3] + z * m[6] + m[9], x * m[1] + y * m[4] + z * m[7] + m[10],
                              x * m[2] + y * m[5] + z * m[8] + m[11], tension))
            yield road_class(int_value(item, SIZE) or 0, int_value(item, SPEED_LIMIT) or 0), nodes


def curve(nodes):
    """Samples the road's curve from the second node to the second last."""
    points = [nodes[1][:3]]
    for i in range(1, len(nodes) - 2):
        p0, p1, p2, p3 = nodes[i - 1], nodes[i], nodes[i + 1], nodes[i + 2]
        t1 = [p1[3] * (p2[k] - p0[k]) for k in range(3)]
        t2 = [p2[3] * (p3[k] - p1[k]) for k in range(3)]
        steps = max(1, math.ceil(math.dist(p1[:3], p2[:3]) / STEP))
        for s in range(1, steps + 1):
            t = s / steps
            h00, h10, h01, h11 = 2 * t**3 - 3 * t**2 + 1, t**3 - 2 * t**2 + t, -2 * t**3 + 3 * t**2, t**3 - t**2
            points.append(tuple(h00 * p1[k] + h10 * t1[k] + h01 * p2[k] + h11 * t2[k] for k in range(3)))
    return points


def simplify(points):
    """Douglas-Peucker in 3D."""
    keep = {0, len(points) - 1}
    pending = [(0, len(points) - 1)]
    while pending:
        a, b = pending.pop()
        start, end = points[a], points[b]
        span = [end[k] - start[k] for k in range(3)]
        length = sum(c * c for c in span) or 1e-9
        worst, at = -1.0, -1
        for i in range(a + 1, b):
            t = max(0.0, min(1.0, sum((points[i][k] - start[k]) * span[k] for k in range(3)) / length))
            d = math.dist(points[i], [start[k] + t * span[k] for k in range(3)])
            if d > worst:
                worst, at = d, i
        if worst > TOLERANCE:
            keep.add(at)
            pending += [(a, at), (at, b)]
    return [points[i] for i in sorted(keep)]


def quantize(point):
    return (round(point[0] * XZ_SCALE), round(point[1] * Y_SCALE), round(point[2] * XZ_SCALE))


def directions(lines, classes):
    """Returns 0 for a two-way road, 1 for one way along its points and 2 for one way against them.

    A highway with a parallel highway beside it is one carriageway of a divided road. Traffic keeps right, so it runs
    the way that has the other carriageway on its left.
    """
    cells = {}
    for index, points in enumerate(lines):
        if classes[index] == 2:
            for point in points:
                cells.setdefault((point[0] // 64, point[2] // 64), []).append((index, point))
    result = [0] * len(lines)
    for index, points in enumerate(lines):
        if classes[index] != 2 or len(points) < 2:
            continue
        middle = len(points) // 2
        a, b = points[max(middle - 1, 0)], points[middle]
        dx, dz = b[0] - a[0], b[2] - a[2]
        length = math.hypot(dx, dz)
        if not length:
            continue
        dx, dz = dx / length, dz / length
        best = None
        for cx in (-1, 0, 1):
            for cz in (-1, 0, 1):
                for other, at in cells.get((b[0] // 64 + cx, b[2] // 64 + cz), ()):
                    if other == index:
                        continue
                    ox, oz = (at[0] - b[0]) / XZ_SCALE, (at[2] - b[2]) / XZ_SCALE
                    side = ox * dz - oz * dx  # positive on the left of travel
                    ahead = ox * dx + oz * dz
                    if TWIN[0] <= abs(side) <= TWIN[1] and abs(ahead) < 20 and (best is None or abs(side) < abs(best)):
                        best = side
        if best is not None:
            result[index] = 1 if best > 0 else 2
    return result


def split_at_junctions(lines, classes):
    """Splits roads where another road ends at their side, and moves that end onto the split point.

    The road data ends a side road at or near the main road's centre line rather than at a node of it, so without the
    split a T junction leaves the side road unconnected.
    """
    cell = math.ceil(SNAP * XZ_SCALE)
    segments = {}
    for index, points in enumerate(lines):
        for i in range(len(points) - 1):
            a, b = points[i], points[i + 1]
            for cx in range(min(a[0], b[0]) // cell, max(a[0], b[0]) // cell + 1):
                for cz in range(min(a[2], b[2]) // cell, max(a[2], b[2]) // cell + 1):
                    segments.setdefault((cx, cz), []).append((index, i))
    reach = SNAP * XZ_SCALE
    cuts = {}
    for index, points in enumerate(lines):
        for side in (0, 1):
            end = points[-side]
            neighbour = points[1] if side == 0 else points[-2]
            best = None
            for cx in (-1, 0, 1):
                for cz in (-1, 0, 1):
                    for other, i in segments.get((end[0] // cell + cx, end[2] // cell + cz), ()):
                        if other == index:
                            continue
                        a, b = lines[other][i], lines[other][i + 1]
                        dx, dz = b[0] - a[0], b[2] - a[2]
                        length = dx * dx + dz * dz
                        t = 0.0 if not length else max(0.0, min(1.0, ((end[0] - a[0]) * dx + (end[2] - a[2]) * dz) / length))
                        at = (a[0] + t * dx, a[1] + t * (b[1] - a[1]), a[2] + t * dz)
                        d = math.hypot(at[0] - end[0], at[2] - end[2])
                        if d > reach or abs(at[1] - end[1]) > RISE * Y_SCALE:
                            continue
                        # The road must arrive at the other road, not run alongside it.
                        if math.hypot(at[0] - neighbour[0], at[2] - neighbour[2]) < d:
                            continue
                        if best is None or d < best[0]:
                            best = (d, other, i, t, at)
            if best is None:
                continue
            _, other, i, t, at = best
            target = lines[other]
            point = tuple(round(c) for c in at)
            # Snap onto the other road's end or node when the projection lands on one.
            if i == 0 and t * math.dist(target[0], target[1]) <= JOIN * XZ_SCALE:
                point = target[0]
            elif i == len(target) - 2 and (1 - t) * math.dist(target[-2], target[-1]) <= JOIN * XZ_SCALE:
                point = target[-1]
            else:
                cuts.setdefault(other, []).append((i, t, point))
            points[-side] = point
    result, result_classes = [], []
    for index, points in enumerate(lines):
        pieces = [list(points)]
        for i, t, point in sorted(cuts.get(index, ()), reverse=True):
            head = pieces[0]
            if point in head:
                at = head.index(point)
                if 0 < at < len(head) - 1:
                    pieces[0:1] = [head[:at + 1], head[at:]]
                continue
            pieces[0:1] = [head[:i + 1] + [point], [point] + head[i + 1:]]
        for piece in pieces:
            piece = [p for k, p in enumerate(piece) if not k or p != piece[k - 1]]
            if len(piece) >= 2:
                result.append(piece)
                result_classes.append(classes[index])
    return result, result_classes


def group_of(count, links):
    """Returns the connected group of each road as a representative road index."""
    parent = list(range(count))

    def find(a):
        while parent[a] != a:
            parent[a] = parent[parent[a]]
            a = parent[a]
        return a

    for end, listed in enumerate(links):
        for other in listed:
            parent[find(end // 2)] = find(other // 2)
    return [find(index) for index in range(count)]


def groups(lines, links):
    """Returns the size in roads of each connected group of roads, largest first."""
    sizes = {}
    for group in group_of(len(lines), links):
        sizes[group] = sizes.get(group, 0) + 1
    return sorted(sizes.values(), reverse=True)


def link_ends(lines):
    """Returns, for each road end (road * 2, + 1 for the last point), the road ends it meets."""
    links = [[] for _ in range(len(lines) * 2)]
    limit = (JOIN * XZ_SCALE) ** 2
    cell_size = math.ceil(JOIN * XZ_SCALE)
    ends = {}
    for index, points in enumerate(lines):
        for side, point in ((0, points[0]), (1, points[-1])):
            ends.setdefault((point[0] // cell_size, point[2] // cell_size), []).append((index * 2 + side, point))
    for cell, members in ends.items():
        for end, point in members:
            for dx in (-1, 0, 1):
                for dz in (-1, 0, 1):
                    for other, at in ends.get((cell[0] + dx, cell[1] + dz), ()):
                        if other // 2 != end // 2 and (point[0] - at[0]) ** 2 + (point[2] - at[2]) ** 2 <= limit and \
                                abs(point[1] - at[1]) <= RISE * Y_SCALE:
                            links[end].append(other)
    return links


def bridge_groups(lines, classes):
    """Adds a straight connector between road ends of separate groups that lie within BRIDGE of each other.

    Roads stop at the edge of a junction, and a wide junction leaves its roads unconnected.
    """
    group = group_of(len(lines), link_ends(lines))
    parent = {g: g for g in group}

    def find(a):
        while parent[a] != a:
            parent[a] = parent[parent[a]]
            a = parent[a]
        return a

    cell = math.ceil(BRIDGE * XZ_SCALE)
    ends = {}
    for index, points in enumerate(lines):
        for point in (points[0], points[-1]):
            ends.setdefault((point[0] // cell, point[2] // cell), []).append((index, point))
    pairs = []
    for (cx, cz), members in ends.items():
        for index, point in members:
            for dx in (-1, 0, 1):
                for dz in (-1, 0, 1):
                    for other, at in ends.get((cx + dx, cz + dz), ()):
                        if group[other] <= group[index] or abs(point[1] - at[1]) > RISE * Y_SCALE:
                            continue
                        d = math.hypot(point[0] - at[0], point[2] - at[2])
                        if d <= BRIDGE * XZ_SCALE:
                            pairs.append((d, index, point, other, at))
    added = 0
    for d, index, point, other, at in sorted(pairs):
        a, b = find(group[index]), find(group[other])
        if a == b:
            continue
        parent[a] = b
        lines.append([point, at])
        classes.append(min(classes[index], classes[other]))
        added += 1
    return lines, classes, added


def build(roads):
    """Returns the polylines, their classes and the end links, without duplicate roads."""
    seen, lines, classes = set(), [], []
    for kind, nodes in roads:
        points = [quantize(p) for p in simplify(curve(nodes))]
        points = [p for i, p in enumerate(points) if not i or p != points[i - 1]]
        key = min(tuple(points), tuple(reversed(points)))
        if len(points) < 2 or key in seen:
            continue
        seen.add(key)
        lines.append(points)
        classes.append(kind)
    lines, classes = split_at_junctions(lines, classes)
    lines, classes, _ = bridge_groups(lines, classes)
    return lines, classes, link_ends(lines)


def write(lines, classes, links, ways, output):
    rows = ["// Generated by tools/roads.py from the game archives. Do not edit.",
            f"// {len(lines)} roads, {sum(len(p) for p in lines)} points. Points are 1/{XZ_SCALE} m in x and z and "
            f"1/{Y_SCALE} m in y.",
            "constexpr RoadPoint roadPoints[]{"]
    for points in lines:
        rows.append("    " + "".join(f"{{{x},{y},{z}}}," for x, y, z in points))
    rows.append("};")
    rows.append("// Road: first point, point count, class (0 minor, 1 main, 2 highway), way (0 both, 1 along the points, "
                "2 against them).")
    rows.append("constexpr Road roadTable[]{")
    first = 0
    for points, kind, way in zip(lines, classes, ways):
        rows.append(f"    {{{first},{len(points)},{kind},{way}}},")
        first += len(points)
    rows.append("};")
    rows.append("// Joined road ends: end e (road * 2, + 1 for the last point) lists roadJoins[roadJoinStart[e]] up to "
                "roadJoinStart[e + 1].")
    starts, joins = [0], []
    for listed in links:
        joins += listed
        starts.append(len(joins))
    rows.append("constexpr unsigned roadJoinStart[]{" + ",".join(map(str, starts)) + "};")
    rows.append("constexpr unsigned short roadJoins[]{" + ",".join(map(str, joins)) + "};")
    output.write_text("\n".join(rows) + "\n", encoding="ascii")


def main():
    lines, classes, links = build(collect(Path(sys.argv[1])))
    output = ROOT / "src/Roads.inc"
    ways = directions(lines, classes)
    write(lines, classes, links, ways, output)
    joined = sum(1 for listed in links if listed)
    sizes = groups(lines, links)
    metres = lambda p: (p[0] / XZ_SCALE, p[1] / Y_SCALE, p[2] / XZ_SCALE)
    length = sum(sum(math.dist(metres(a), metres(b)) for a, b in zip(p, p[1:])) for p in lines) / 1000
    print(output, len(lines), "roads", sum(len(p) for p in lines), "points", f"{length:.0f} km",
          f"{joined} of {len(links)} ends joined", sum(1 for w in ways if w), "one-way carriageways",
          f"{len(sizes)} groups, largest {sizes[:5]}")


if __name__ == "__main__":
    main()
