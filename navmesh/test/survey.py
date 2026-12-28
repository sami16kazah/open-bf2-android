#!/usr/bin/env python3
"""Reads a level of the player's own Battlefield 2 copy into a survey file for navtest: the ground, the objects'
collision meshes, the water, the combat areas and the start points of one layout. A rough stand-in for the engine's
survey (BFObjectEnvironment::surveyForNavigation), to work on navmesh/NavBuilder.cpp without a game.

  survey.py <mods/bf2 folder> <level folder> <gpm_cq/64> <output file>
"""
import math, os, re, struct, sys, zipfile
import numpy as np


def lines(data):
    return data.decode('latin1').replace('\r', '').split('\n')


class Archives:
    def __init__(self, mod, level):
        self.files = {}
        for name in ('Objects_server.zip', 'Booster_server.zip', 'Objects_client.zip', 'Booster_client.zip'):
            path = os.path.join(mod, name)
            if os.path.isfile(path):
                self.add(zipfile.ZipFile(path), 'objects/')
        self.level = zipfile.ZipFile(os.path.join(level, 'server.zip'))
        self.names = {n.lower(): n for n in self.level.namelist()}
        for low, n in self.names.items():
            if low.startswith('objects/'):
                self.files[low] = (self.level, n)

    def add(self, archive, prefix):
        for n in archive.namelist():
            self.files.setdefault(prefix + n.lower().lstrip('/'), (archive, n))

    def read(self, name):
        a, n = self.files[name]
        return a.read(n)

    def own(self, name):
        return self.level.read(self.names[name.lower()]) if name.lower() in self.names else b''


def collision(data):
    """{collision type: (points, corners)} of the first part."""
    o = 0

    def u32():
        nonlocal o
        o += 4
        return struct.unpack_from('<I', data, o - 4)[0]
    u32()
    version = u32()
    out = {}
    for g in range(u32()):
        for part in range(u32()):
            for k in range(u32()):
                kind = u32() if version >= 9 else k
                n = u32()
                faces = np.frombuffer(data, '<u2', n * 4, o).reshape(-1, 4)[:, :3]
                o += n * 8
                v = u32()
                points = np.frombuffer(data, '<f4', v * 3, o).reshape(-1, 3)
                o += v * 12 + v * 2 + 24
                o += 1
                if data[o - 1:o] == b'1':
                    o += 24
                    n = u32()
                    o += 16 * n
                    n = u32()
                    o += 2 * n
                    if version >= 10:
                        n = u32()
                        o += 4 * n
                if g == 0 and part == 0:
                    out[kind] = (points, faces)
    if 2 not in out and 1 in out:
        out[2] = out[1]
    return out


def rotation(text):
    yaw, pitch, roll = (math.radians(float(x)) for x in text.split('/'))
    cy, sy, cp, sp, cr, sr = math.cos(yaw), math.sin(yaw), math.cos(pitch), math.sin(pitch), math.cos(roll), math.sin(roll)
    # row vectors: roll, then pitch, then yaw
    z = np.array([[cr, sr, 0], [-sr, cr, 0], [0, 0, 1]])
    x = np.array([[1, 0, 0], [0, cp, sp], [0, -sp, cp]])
    y = np.array([[cy, 0, -sy], [0, 1, 0], [sy, 0, cy]])
    return z @ x @ y


def vector(text):
    return np.array([float(x) for x in text.split('/')])


class Templates:
    def __init__(self, archives):
        self.a = archives
        self.kind, self.mesh, self.children, self.part, self.solid = {}, {}, {}, {}, set()
        self.meshes = {}
        for name in archives.files:
            if name.endswith('.collisionmesh'):
                self.meshes[os.path.basename(name)[:-14]] = name
        self.cache = {}
        for name in archives.files:
            if name.endswith(('.con', '.tweak')):
                self.script(archives.read(name))

    def script(self, data):
        now = None
        for line in lines(data):
            w = line.split()
            if len(w) < 2:
                continue
            k = w[0].lower()
            if k in ('objecttemplate.create', 'objecttemplate.activesafe') and len(w) > 2:
                now = w[2].lower()
                self.kind.setdefault(now, w[1].lower())
            elif now is None:
                continue
            elif k == 'objecttemplate.collisionmesh':
                self.mesh[now] = w[1].lower()
            elif k == 'objecttemplate.hascollisionphysics' and w[1] == '1':
                self.solid.add(now)
            elif k == 'objecttemplate.addtemplate':
                self.children.setdefault(now, []).append([w[1].lower(), np.zeros(3), np.eye(3)])
            elif k == 'objecttemplate.setposition' and self.children.get(now):
                self.children[now][-1][1] = vector(w[1])
            elif k == 'objecttemplate.setrotation' and self.children.get(now):
                self.children[now][-1][2] = rotation(w[1])

    def shape(self, name):
        mesh = self.mesh.get(name)
        if mesh not in self.cache:
            path = self.meshes.get(mesh)
            self.cache[mesh] = collision(self.a.read(path)) if path else {}
        return self.cache[mesh]


def place(templates, name, turn, at, out, depth=0):
    if depth > 4 or templates.kind.get(name) in ('ladder', 'zipline'):
        return
    if name in templates.solid:
        shape = templates.shape(name)
        for kind, lists in ((2, out['foot']), (1, out['vehicle'])):
            if kind in shape:
                points, faces = shape[kind]
                if len(faces):
                    lists.append((points @ turn + at)[faces].reshape(-1, 3))
    for child, where, how in templates.children.get(name, ()):
        place(templates, child, how @ turn, where @ turn + at, out, depth + 1)


def objects(templates, data, out):
    name, turn, at = None, np.eye(3), np.zeros(3)

    def done():
        if name and name in templates.kind:
            place(templates, name, turn, at, out)
        elif name:
            out['unknown'][name] = out['unknown'].get(name, 0) + 1
    skip = 0
    for line in lines(data):
        w = line.split()
        if not w:
            continue
        k = w[0].lower()
        if k == 'if' and 'bf2editor' in line.lower() and '==' in line:
            skip += 1
        elif k == 'endif' and skip:
            skip -= 1
        elif k == 'elseif' and skip:
            skip = 0
        if skip or len(w) < 2:
            continue
        if k == 'object.create':
            done()
            name, turn, at = w[1].lower(), np.eye(3), np.zeros(3)
        elif k == 'object.absoluteposition':
            at = vector(w[1])
        elif k == 'object.rotation':
            turn = rotation(w[1])
        elif k == 'object.absolutetransformation':
            m = [[float(x) for x in row.split('/')] for row in re.findall(r'\[([^\[\]]+)\]', line)]
            turn, at = np.array([r[:3] for r in m[:3]]), np.array(m[3][:3])
    done()


def layout(templates, data):
    kind, points, areas, now, area = {}, [], [], None, None
    for line in lines(data):
        w = line.split()
        if not w:
            continue
        k = w[0].lower()
        if k == 'objecttemplate.create' and len(w) > 2:
            kind[w[2].lower()] = w[1].lower()
        elif k == 'object.create' and len(w) > 1:
            now = w[1].lower()
        elif k == 'object.absoluteposition' and now and len(w) > 1:
            points.append((kind.get(now, '?'), now, vector(w[1])))
        elif k == 'combatarea.create':
            area = dict(points=[], team=0, vehicles=4, excludes=False)
            areas.append(area)
        elif area is None or len(w) < 2:
            continue
        elif k == 'combatarea.addareapoint':
            area['points'] += [float(x) for x in w[1].split('/')]
        elif k == 'combatarea.team':
            area['team'] = int(w[1])
        elif k == 'combatarea.vehicles':
            area['vehicles'] = int(w[1])
        elif k in ('combatarea.inverted', 'combatarea.isexclusion'):
            area['excludes'] = w[1] == '1'
    return points, areas


def main(mod, level, mode, target):
    a = Archives(mod, level)
    t = Templates(a)
    text = lines(a.own('Heightdata.con'))
    first = {}
    for line in text:
        w = line.split()
        if len(w) > 1:
            first.setdefault(w[0].lower(), w[1:])
    width, depth = (int(x) for x in first['heightmap.setsize'])
    scale = [float(x) for x in first['heightmap.setscale'][0].split('/')]
    raw = a.own('HeightmapPrimary.raw')
    heights = np.frombuffer(raw, '<u2', width * depth).astype('<f4') * scale[1]
    water = float(first.get('heightmapcluster.setseawaterlevel', ['-1000000'])[0])
    out = dict(foot=[], vehicle=[], unknown={})
    objects(t, a.own('StaticObjects.con'), out)
    objects(t, a.own('Overgrowth/OvergrowthCollision.con'), out)
    points, areas = layout(t, a.own(f'GameModes/{mode}/GamePlayObjects.con'))
    areas = [x for x in areas if len(x['points']) >= 6 and x['team'] == 0 and x['vehicles'] in (0, 4)]
    foot = [p for k, _, p in points if k in ('controlpoint', 'spawnpoint')]
    drive = [p for k, _, p in points if k in ('controlpoint', 'objectspawner')]
    foot, drive = (np.array(x, '<f4').reshape(-1, 3) for x in (foot, drive))
    for who in ('foot', 'vehicle'):
        solids = np.concatenate(out[who]).astype('<f4') if out[who] else np.zeros((0, 3), '<f4')
        with open(f'{target}.{who}', 'wb') as f:
            f.write(struct.pack('<3f2i', -(width - 1) * scale[0] / 2, -(depth - 1) * scale[2] / 2, scale[0], width, depth))
            f.write(struct.pack('<i', len(heights)) + heights.tobytes())
            f.write(struct.pack('<if', 1, water))
            f.write(struct.pack('<i', len(solids)) + solids.tobytes())
            f.write(struct.pack('<ii', 0, 0))                     # water meshes, parts
            f.write(struct.pack('<i', len(areas)))
            for x in areas:
                f.write(struct.pack('<ii', int(x['excludes']), len(x['points'])) + np.array(x['points'], '<f4').tobytes())
            f.write(struct.pack('<i', len(foot)) + foot.tobytes())
            f.write(struct.pack('<i', len(drive)) + drive.tobytes())
        print(who, len(solids) // 3, 'triangles', end='; ')
    print(os.path.basename(level), mode, f'{width}x{depth} step {scale[0]} water {water}', len(areas), 'areas', len(foot), 'foot',
          len(drive), 'vehicle; unknown objects', sum(out['unknown'].values()), list(out['unknown'].items())[:5])


if __name__ == '__main__':
    main(*sys.argv[1:5])
