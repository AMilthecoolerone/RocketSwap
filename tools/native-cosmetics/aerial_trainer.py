"""Freeplay aerial orientation trainer, built as a reversible TAGame.upk edit.

No DLL, no injection, no BakkesMod. The stock HUDBase_TA.DrawHUD callback
(every rendered frame, canvas available) keeps its complete original body; the
trainer is appended where the stock function returns. Every step is guarded so
it only runs when the local pawn is a Car_TA whose GameEvent reports
IsPlayingOfflineFreeplay() (the game's own check; modern Freeplay is a Soccar
event with the Freeplay match type). Online matches, custom
training, replays and menus see an unchanged early exit.

Gameplay: the car is held at the middle of the field, high in the air, while
its rotation stays under normal aerial control. A wireframe ghost car flies in
from beyond the car (seen from the camera) and reaches it when the round timer
ends. Accuracy is how closely the car's nose and roof match the ghost's at
that moment. A run has 256 ghosts and keeps score, accuracy and combo.

Per-run state and per-frame drawing scratch live in movement and attachment
fields of the HUD actor itself, which has no physics, base or rendered
components, and is recreated with each map load.
"""
from __future__ import annotations

import argparse
import io
import json
import struct
import sys
from pathlib import Path

from underglow_package import Code, bytes_code, ref, integer, number, call, cat, context, value, Script

MARKER = 'RSAerial:'
RUNNING = 913000
FINISHED = 913001

DIFFICULTIES = {
    # round seconds, hit threshold (percent), ghost start distance (uu)
    'easy': dict(label='Easy', seconds=3.0, threshold=70, distance=1600.0),
    'medium': dict(label='Medium', seconds=2.2, threshold=78, distance=1800.0),
    'hard': dict(label='Hard', seconds=1.6, threshold=85, distance=2000.0),
}
TARGETS = 256
PIN_Z = 1100.0
# Ghost car bodies: product ID (RocketSwap's item catalog) and hitbox half
# extents (forward, right, up). Fennec shares the Octane hitbox.
BODIES = {
    'octane': dict(label='Octane', product=23, half=(59.0, 42.1, 18.1)),
    'dominus': dict(label='Dominus', product=403, half=(64.0, 41.6, 15.7)),
    'fennec': dict(label='Fennec', product=4284, half=(59.0, 42.1, 18.1)),
}

# Imports added to TAGame when absent. Every path exists in the shipped Engine.
EXTRA_ENGINE = ['HUD.RenderDelta', 'Canvas.Draw2DLine', 'Canvas.ClipY', 'Canvas.DrawColor',
                'Actor.PrePivot', 'Actor.RelativeLocation', 'Camera.CameraCache',
                'Camera.TCameraCache', 'Camera.TCameraCache.POV',
                'Actor.RotationRate', 'Actor.RelativeRotation', 'Actor.DrawScale3D', 'Actor.DrawScale',
                'Actor.Rotation', 'Actor.Children', 'Actor.SetCollision']


def add_imports(package, engine):
    """Return a reparsed package whose import table also has EXTRA_ENGINE."""
    import rl_upk_editor as u
    names = list(package.names)
    imports = list(package.imports)
    paths = {package.resolve_object_path(-i): -i for i in range(1, len(imports) + 1)}
    engine_paths = {engine.resolve_object_path(i): i for i in range(1, len(engine.exports) + 1)}

    def fname(text):
        return u.FNameRef(u._ensure_name_entry(names, text).name_index, -1)

    def external(path):
        scoped = 'Engine.' + path if path else 'Engine'
        if scoped in paths:
            return paths[scoped]
        if path:
            if path not in engine_paths:
                raise ValueError('Engine symbol missing: ' + path)
            e = engine.exports[engine_paths[path] - 1]
            outer = external(engine.resolve_object_path(e.outer_index)) if e.outer_index else external('')
            cls = engine.export_class_name(e)
            name = engine.resolve_name(e.object_name)
            cp = 'Engine' if e.class_index > 0 else u._class_package_and_name_for_ref(engine, e.class_index)[0]
        else:
            outer, cls, name, cp = 0, 'Package', 'Engine', 'Core'
        imports.append(u.ImportEntry(len(imports), fname(cp), fname(cls), outer, fname(name)))
        paths[scoped] = -len(imports)
        return -len(imports)

    for path in EXTRA_ENGINE:
        external(path)
    return u.parse_decrypted_package_bytes(package.file_path, u._replace_header_tables(package, names, imports))


class Symbols:
    def __init__(self, package):
        self.map = {package.resolve_object_path(i): i for i in range(1, len(package.exports) + 1)}
        self.map.update({package.resolve_object_path(-i): -i for i in range(1, len(package.imports) + 1)})

    def __getitem__(self, name):
        if name not in self.map:
            raise ValueError('Missing aerial trainer symbol: ' + name)
        return self.map[name]


# ---------------------------------------------------------------- encoding
EMPTY = bytes_code(b'\x48')
NONE = bytes_code(b'\x2a')
FALSE = bytes_code(b'\x28')
TRUE = bytes_code(b'\x27')
SELF = bytes_code(b'\x17')


def nat(index, *args):
    # Only single-byte native tokens. RL's script loader rejects the stock UE3
    # extended-native tokens (0x60-0x6F): 'Bad expr token 61' at startup.
    if not 0x70 <= index <= 0xff:
        raise ValueError('Unsupported native index %#x' % index)
    return bytes_code(bytes((index,))) + cat(args) + bytes_code(b'\x16')


def vec(x, y, z):
    return Code(b'\x23' + struct.pack('<fff', x, y, z), 13)


def byte(v):
    return bytes_code(b'\x24' + bytes((v,)))


def text(s):
    return bytes_code(b'\x1f' + s.encode('ascii') + b'\0')


def cast(kind, expr):
    return bytes_code(b'\x38' + bytes((kind,))) + expr


def let(lhs, rhs):
    return bytes_code(b'\x0f') + lhs + rhs


def struct_member(prop, owner, expr, copy=False, modify=False):
    return Code(b'\x35' + struct.pack('<ii', prop, owner) + bytes((1 if copy else 0, 1 if modify else 0)), 19) + expr


# Core natives (indices read from the installed Core package; see validate()).
ADD_FF, SUB_FF, MUL_FF, DIV_FF = 0xae, 0xaf, 0xab, 0xac
LESSEQ_FF, GREATEREQ_FF, GREATER_FF = 0xb2, 0xb3, 0xb1
FMIN, FCLAMP, ABS = 0xf4, 0xf6, 0xba
ADD_II, SUB_II, MUL_II, DIV_II = 0x92, 0x93, 0x90, 0x91
LESS_II, GREATEREQ_II, EQ_II, MIN_II = 0x96, 0x99, 0x9a, 0xf9
NE_OO = 0xce
ADD_VV, SUB_VV, MUL_VF, DOT, CROSS, NORMAL, VRAND = 0xd7, 0xd8, 0xd4, 0xdb, 0xdc, 0xe2, 0xfc
GET_AXES, RAND = 0xe5, 0xa7
CONCAT, LOG = 0xf8, 0xe7
INT_TO_STRING, FLOAT_TO_STRING, INT_TO_FLOAT, FLOAT_TO_INT, ROTATOR_TO_VECTOR = 0x53, 0x55, 0x3f, 0x44, 0x39

EXPECTED_NATIVES = {
    'Add_FloatFloat': ADD_FF, 'Subtract_FloatFloat': SUB_FF, 'Multiply_FloatFloat': MUL_FF,
    'Divide_FloatFloat': DIV_FF, 'LessEqual_FloatFloat': LESSEQ_FF, 'GreaterEqual_FloatFloat': GREATEREQ_FF,
    'Greater_FloatFloat': GREATER_FF, 'FMin': FMIN, 'FClamp': FCLAMP, 'Abs': ABS,
    'Add_IntInt': ADD_II, 'Subtract_IntInt': SUB_II, 'Multiply_IntInt': MUL_II, 'Divide_IntInt': DIV_II,
    'Less_IntInt': LESS_II, 'GreaterEqual_IntInt': GREATEREQ_II, 'EqualEqual_IntInt': EQ_II, 'Min': MIN_II,
    'NotEqual_ObjectObject': NE_OO, 'Add_VectorVector': ADD_VV, 'Subtract_VectorVector': SUB_VV,
    'Multiply_VectorFloat': MUL_VF, 'Dot_VectorVector': DOT, 'Cross_VectorVector': CROSS, 'Normal': NORMAL,
    'VRand': VRAND, 'GetAxes': GET_AXES, 'Rand': RAND, 'Concat_StrStr': CONCAT, 'LogInternal': LOG,
}


def check_core_natives(core):
    """Refuse to build if the installed Core assigns different native indices."""
    found = {}
    for i, item in enumerate(core.exports, 1):
        if core.export_class_name(item) != 'Function':
            continue
        name = core.resolve_object_path(i)
        if not name.startswith('Object.') or name[7:] not in EXPECTED_NATIVES:
            continue
        raw = core.object_data(item)
        size = struct.unpack_from('<I', raw, 44)[0]
        found[name[7:]] = struct.unpack_from('<H', raw, 48 + size)[0]
    wrong = {k: (v, found.get(k)) for k, v in EXPECTED_NATIVES.items() if found.get(k) != v}
    if wrong:
        raise ValueError('Installed Core native table differs: ' + repr(wrong))


# ---------------------------------------------------------------- program
class Trainer:
    # Run state lives on the HUD actor itself (one per map load, so a fresh
    # Freeplay session starts a fresh run). The HUD has no physics, base or
    # rendered components, so these movement/attachment fields are inert.
    # phase: 0 new HUD, 1 hook logged, RUNNING, FINISHED. streak packs the
    # combo and the last ghost's accuracy as combo * 1000 + accuracy. The
    # ghost's orientation is the HUD's own Rotation.
    INTS = {
        'phase': ('RotationRate', 'Pitch'), 'score': ('RotationRate', 'Yaw'), 'done': ('RotationRate', 'Roll'),
        'hits': ('RelativeRotation', 'Pitch'), 'streak': ('RelativeRotation', 'Yaw'),
        'accuracy_sum': ('RelativeRotation', 'Roll'),
    }
    # Per-frame scratch vectors on the HUD actor (rewritten before each use).
    SCRATCH = ('Engine.Actor.Velocity', 'Engine.Actor.Acceleration', 'Engine.Actor.PrePivot',
               'Engine.Actor.RelativeLocation', 'Engine.Actor.DrawScale3D')

    def __init__(self, s, difficulty, body='octane', hitboxes=True):
        self.s = s
        self.d = DIFFICULTIES[difficulty]
        self.body = BODIES[body]
        self.hitboxes = hitboxes

    # object helpers
    def i(self, name):
        return ref(0x01, self.s[name])

    def member(self, obj, name):
        prop = self.s[name]
        return value(context(obj, ref(0x01, prop), prop))

    def invoke(self, obj, function, *args, returns=None):
        return value(context(obj, call(self.s[function], *args), self.s[returns] if returns else 0))

    @property
    def pc(self):
        return self.i('Engine.HUD.PlayerOwner')

    @property
    def car(self):
        # Car_Freeplay_TA is a subclass, so this also accepts the Freeplay car.
        return ref(0x2e, self.s['Car_TA']) + self.member(self.pc, 'Engine.Controller.Pawn')

    @property
    def event(self):
        return self.member(self.car, 'Car_TA.GameEvent')

    def freeplay(self):
        # Same final call the game itself makes (MatchType is the Freeplay type).
        return self.invoke(self.event, 'GameEvent_TA.IsPlayingOfflineFreeplay',
                           returns='GameEvent_TA.IsPlayingOfflineFreeplay.ReturnValue')

    def rotator(self, prop, axis, write=False):
        return struct_member(self.s['Core.Object.Rotator.' + axis], self.s['Core.Object.Rotator'],
                             self.i('Engine.Actor.' + prop), modify=write)

    def get(self, name):
        return self.rotator(*self.INTS[name])

    def put(self, name, rhs):
        return let(self.rotator(*self.INTS[name], write=True), rhs)

    phase = property(lambda self: self.get('phase'))
    score = property(lambda self: self.get('score'))
    done = property(lambda self: self.get('done'))
    hits = property(lambda self: self.get('hits'))
    streak = property(lambda self: self.get('streak'))
    accuracy_sum = property(lambda self: self.get('accuracy_sum'))
    combo = property(lambda self: nat(DIV_II, self.streak, integer(1000)))
    last_accuracy = property(lambda self: nat(SUB_II, self.streak, nat(MUL_II, self.combo, integer(1000))))
    timer = property(lambda self: self.i('Engine.Actor.DrawScale'))
    target = property(lambda self: self.i('Engine.Actor.Rotation'))

    # The ghost car: a garage preview car (CarPreviewActor_TA, the same class the
    # game's SeqAct_SpawnCarColors_TA spawns into maps) owned by the HUD, so it
    # is found again as the HUD's only child actor.
    @property
    def children(self):
        return self.i('Engine.Actor.Children')

    def child_count(self):
        return bytes_code(b'\x57\x01') + self.children

    @property
    def ghost_car(self):
        return ref(0x2e, self.s['CarPreviewActor_TA']) + bytes_code(b'\x57\x00\x00\x25') + self.children

    def default_loadout(self):
        # GameData_TA.default.DefaultLoadouts[0], encoded as the game encodes it.
        prop = self.s['GameData_TA.DefaultLoadouts']
        body = ref(0x02, prop)
        element = (bytes_code(b'\x12\x00') + ref(0x20, self.s['GameData_TA']) +
                   Code(struct.pack('<HiB', body.memory, prop, 0), 11) + body)
        return value(bytes_code(b'\x1a\x25') + element)

    def body_slot(self):
        # GameData_TA.default.BodySlot.SlotIndex, as SeqAct_SpawnCarColors_TA reads it.
        prop = self.s['GameData_TA.BodySlot']
        body = ref(0x02, prop)
        slot = (bytes_code(b'\x12\x00') + ref(0x20, self.s['GameData_TA']) +
                Code(struct.pack('<HiB', body.memory, prop, 0), 11) + body)
        return self.member(slot, 'ProductSlot_TA.SlotIndex')

    def spawn_ghost_car(self, s):
        s.unless(nat(EQ_II, self.child_count(), integer(0)), 'spawned')
        s.add(call(self.s['Engine.Actor.Spawn'], ref(0x20, self.s['CarPreviewActor_TA']), SELF, EMPTY,
                   vec(0.0, 0.0, PIN_Z + 600.0), EMPTY, EMPTY, TRUE))
        s.unless(nat(GREATEREQ_II, self.child_count(), integer(1)), 'spawned')
        s.unless(nat(NE_OO, self.ghost_car, NONE), 'spawned')
        s.add(self.invoke(self.ghost_car, 'Engine.Actor.SetCollision', FALSE, FALSE, TRUE))
        # Loadout = GameData_TA.default.DefaultLoadouts[0] with the chosen body,
        # applied through ForceSetLoadout (the game's own unconditional path).
        loadout = self.member(self.ghost_car, 'CarPreviewActor_TA.Loadout')
        s.add(let(loadout, self.default_loadout()))
        products = struct_member(self.s['_Types_TA.ClientLoadoutData.Products'], self.s['_Types_TA.ClientLoadoutData'],
                                 context(self.ghost_car, ref(0x01, self.s['CarPreviewActor_TA.Loadout']),
                                         self.s['CarPreviewActor_TA.Loadout']), modify=True)
        s.add(let(bytes_code(b'\x57\x00\x00') + self.body_slot() + products, integer(self.body['product'])))
        s.add(self.invoke(self.ghost_car, 'CarPreviewActor_TA.ForceSetLoadout', loadout, EMPTY))
        s.add(self.log(text(MARKER + ' ghost car spawned ' + self.body['label'])))
        s.mark('spawned')

    def with_ghost_car(self, s, label, *statements):
        s.unless(nat(GREATEREQ_II, self.child_count(), integer(1)), label)
        s.unless(nat(NE_OO, self.ghost_car, NONE), label)
        for statement in statements:
            s.add(statement)
        s.mark(label)

    def hit_points(self):
        return nat(ADD_II, nat(MUL_II, self.last_accuracy, integer(3)),
                   nat(MUL_II, nat(MIN_II, self.combo, integer(20)), integer(10)))

    def miss_points(self):
        return nat(DIV_II, self.last_accuracy, integer(2))

    # canvas
    @property
    def canvas(self):
        return self.i('Engine.HUD.Canvas')

    def clip(self, axis):
        return self.member(self.canvas, 'Engine.Canvas.Clip' + axis)

    def sx(self, fraction, offset=0.0):
        return nat(ADD_FF, nat(MUL_FF, self.clip('X'), number(fraction)), number(offset))

    def sy(self, fraction, offset=0.0):
        return nat(ADD_FF, nat(MUL_FF, self.clip('Y'), number(fraction)), number(offset))

    def color(self, r, g, b, a=255):
        return self.invoke(self.canvas, 'Engine.Canvas.SetDrawColor', byte(r), byte(g), byte(b), byte(a))

    def at(self, x, y):
        return self.invoke(self.canvas, 'Engine.Canvas.SetPos', x, y, EMPTY)

    def write(self, script, x, y, message, scale=1.0):
        script.add(self.at(x, y))
        script.add(self.invoke(self.canvas, 'Engine.Canvas.DrawText', message, FALSE, number(scale), number(scale), EMPTY))

    def rect(self, script, x, y, w, h):
        script.add(self.at(x, y))
        script.add(self.invoke(self.canvas, 'Engine.Canvas.DrawRect', w, h, EMPTY))

    def line(self, x1, y1, x2, y2):
        draw_color = self.member(self.canvas, 'Engine.Canvas.DrawColor')
        return self.invoke(self.canvas, 'Engine.Canvas.Draw2DLine', x1, y1, x2, y2, draw_color)

    def project(self, point, axis):
        projected = context(self.canvas, call(self.s['Engine.Canvas.Project'], point), self.s['Engine.Canvas.Project.ReturnValue'])
        return value(struct_member(self.s['Core.Object.Vector.' + axis], self.s['Core.Object.Vector'], projected, copy=True))

    def world_line(self, a, b):
        return self.line(self.project(a, 'X'), self.project(a, 'Y'), self.project(b, 'X'), self.project(b, 'Y'))

    def log(self, message):
        return nat(LOG, message, EMPTY, EMPTY)

    # orientation (GetAxes into HUD scratch, the same form as AIProxy_TA/Goal_TA)
    @property
    def car_rotation(self):
        return self.member(self.car, 'Engine.Actor.Rotation')

    def slot(self, n):
        return self.i(self.SCRATCH[n])

    def car_axes(self, script):
        """Car forward/right/up into scratch 1-3."""
        script.add(nat(GET_AXES, self.car_rotation, self.slot(1), self.slot(2), self.slot(3)))

    def target_axes(self, script):
        """Target forward into scratch 0, target up into scratch 4 (1 is junk)."""
        script.add(nat(GET_AXES, self.target, self.slot(0), self.slot(1), self.slot(4)))

    def input(self, axis):
        inputs = context(self.car, ref(0x01, self.s['Vehicle_TA.Input']), self.s['Vehicle_TA.Input'])
        return value(struct_member(self.s['_Types_TA.VehicleInputs.' + axis], self.s['_Types_TA.VehicleInputs'], inputs))

    def ghost_box(self, script, center, rgb):
        c, f, r, u = (self.slot(n) for n in range(4))
        script.add(nat(GET_AXES, self.target, f, r, u))
        half = self.body['half']
        script.add(let(f, nat(MUL_VF, f, number(half[0]))))
        script.add(let(r, nat(MUL_VF, r, number(half[1]))))
        script.add(let(u, nat(MUL_VF, u, number(half[2]))))
        script.add(let(c, center))
        self.edges(script, rgb)

    def car_box(self, script, center, rgb):
        c, f, r, u = (self.slot(n) for n in range(4))
        self.car_axes(script)
        half = self.body['half']
        script.add(let(f, nat(MUL_VF, f, number(half[0]))))
        script.add(let(r, nat(MUL_VF, r, number(half[1]))))
        script.add(let(u, nat(MUL_VF, u, number(half[2]))))
        script.add(let(c, center))
        self.edges(script, rgb)

    def edges(self, script, rgb):
        c, f, r, u = (self.slot(n) for n in range(4))
        script.add(self.color(*rgb))

        def corner(signs):
            expr = self.slot(0)
            for sign, n in zip(signs, (1, 2, 3)):
                expr = nat(ADD_VV if sign > 0 else SUB_VV, expr, self.slot(n))
            return expr
        signs = [(a, b, c2) for a in (-1, 1) for b in (-1, 1) for c2 in (-1, 1)]
        for a in signs:
            for b in signs:
                if a < b and sum(x != y for x, y in zip(a, b)) == 1:
                    script.add(self.world_line(corner(a), corner(b)))
        # nose and roof markers make the target orientation readable
        nose = nat(ADD_VV, c, f)
        script.add(self.world_line(nose, nat(ADD_VV, c, nat(MUL_VF, f, number(1.9)))))
        roof = nat(ADD_VV, c, u)
        script.add(self.world_line(roof, nat(ADD_VV, c, nat(MUL_VF, u, number(3.0)))))

    def new_target(self, script):
        for axis in ('Pitch', 'Yaw', 'Roll'):
            script.add(let(self.rotator('Rotation', axis, write=True), nat(RAND, integer(65536))))
        script.add(let(self.timer, number(self.d['seconds'])))

    def build(self):
        s = Script()
        d = self.d
        # Guard: a player controller, then a one-time log proving the hook runs.
        s.unless(nat(NE_OO, self.pc, NONE), 'end')
        s.unless(nat(EQ_II, self.phase, integer(0)), 'logged')
        s.add(self.put('phase', integer(1)))
        s.add(self.log(text(MARKER + ' hook active')))
        s.mark('logged')
        # Only offline Freeplay with a car and a canvas.
        s.unless(nat(NE_OO, self.car, NONE), 'end')
        s.unless(nat(NE_OO, self.event, NONE), 'end')
        s.unless(self.freeplay(), 'end')
        s.unless(nat(NE_OO, self.canvas, NONE), 'end')

        # New run.
        s.unless(nat(LESS_II, self.phase, integer(RUNNING)), 'ready')
        for name in ('score', 'done', 'hits', 'streak', 'accuracy_sum'):
            s.add(self.put(name, integer(0)))
        self.new_target(s)
        s.add(self.put('phase', integer(RUNNING)))
        s.add(self.log(text(MARKER + ' run started ' + d['label'])))
        s.mark('ready')

        # Hold the car mid-air at the centre; rotation stays player controlled.
        body = self.member(self.car, 'Engine.Actor.CollisionComponent')
        s.add(self.invoke(body, 'Engine.PrimitiveComponent.SetRBPosition', vec(0.0, 0.0, PIN_Z), EMPTY))
        s.add(self.invoke(body, 'Engine.PrimitiveComponent.SetRBLinearVelocity', vec(0.0, 0.0, 0.0), EMPTY))
        self.spawn_ghost_car(s)

        delta = nat(FMIN, self.i('Engine.HUD.RenderDelta'), number(0.1))
        s.add(let(self.timer, nat(SUB_FF, self.timer, delta)))

        # Finished screen counts down, then a new run starts.
        s.unless(nat(EQ_II, self.phase, integer(FINISHED)), 'running')
        s.unless(nat(LESSEQ_FF, self.timer, number(0.0)), 'results')
        s.add(self.put('phase', integer(1)))
        s.mark('results')
        self.with_ghost_car(s, 'hidecar', self.invoke(self.ghost_car, 'Engine.Actor.SetHidden', TRUE))
        self.panel(s)
        self.write(s, self.sx(0.5, -260.0), self.sy(0.42), text('RUN COMPLETE'), 2.4)
        self.write(s, self.sx(0.5, -260.0), self.sy(0.42, 52.0),
                   cat_strings('Final score ', cast(INT_TO_STRING, self.score), '   Accuracy ', self.accuracy_text(), '%'), 1.5)
        self.write(s, self.sx(0.5, -260.0), self.sy(0.42, 86.0),
                   cat_strings('Hits ', cast(INT_TO_STRING, self.hits), ' / ' + str(TARGETS), '   New run in ',
                               cast(INT_TO_STRING, cast(FLOAT_TO_INT, self.timer)), 's'), 1.3)
        s.jump('end')

        s.mark('running')
        # Ghost reached the car: score this target.
        s.unless(nat(LESSEQ_FF, self.timer, number(0.0)), 'draw')
        self.target_axes(s)
        self.car_axes(s)
        match = nat(MUL_FF, nat(ADD_FF, nat(DOT, self.slot(0), self.slot(1)),
                                nat(DOT, self.slot(4), self.slot(3))), number(0.5))
        accuracy = cast(FLOAT_TO_INT, nat(MUL_FF, nat(FCLAMP, match, number(0.0), number(1.0)), number(100.0)))
        s.add(self.put('streak', nat(ADD_II, nat(MUL_II, self.combo, integer(1000)), accuracy)))
        s.add(self.put('accuracy_sum', nat(ADD_II, self.accuracy_sum, self.last_accuracy)))
        s.add(self.put('done', nat(ADD_II, self.done, integer(1))))
        s.unless(nat(GREATEREQ_II, self.last_accuracy, integer(d['threshold'])), 'miss')
        s.add(self.put('hits', nat(ADD_II, self.hits, integer(1))))
        s.add(self.put('streak', nat(ADD_II, self.streak, integer(1000))))
        s.add(self.put('score', nat(ADD_II, self.score, self.hit_points())))
        s.jump('scored')
        s.mark('miss')
        s.add(self.put('streak', self.last_accuracy))
        s.add(self.put('score', nat(ADD_II, self.score, self.miss_points())))
        s.mark('scored')
        s.add(self.log(cat_strings(MARKER + ' ghost ', cast(INT_TO_STRING, self.done), ' accuracy ',
                                   cast(INT_TO_STRING, self.last_accuracy))))
        s.unless(nat(GREATEREQ_II, self.done, integer(TARGETS)), 'next')
        s.add(self.put('phase', integer(FINISHED)))
        s.add(let(self.timer, number(8.0)))
        s.add(self.log(cat_strings(MARKER + ' run complete score ', cast(INT_TO_STRING, self.score))))
        s.jump('end')
        s.mark('next')
        self.new_target(s)

        s.mark('draw')
        # Ghost: from beyond the car (as seen by the camera) to the car.
        pov = context(self.member(self.pc, 'Engine.PlayerController.PlayerCamera'),
                      ref(0x01, self.s['Engine.Camera.CameraCache']), self.s['Engine.Camera.CameraCache'])
        pov = struct_member(self.s['Engine.Camera.TCameraCache.POV'], self.s['Engine.Camera.TCameraCache'], pov)
        camera = value(struct_member(self.s['Core.Object.TPOV.Location'], self.s['Core.Object.TPOV'], pov))
        car_location = self.member(self.car, 'Engine.Actor.Location')
        # Straight ahead of the camera, level with the car.
        view = nat(SUB_VV, car_location, camera)
        level = nat(SUB_VV, view, nat(MUL_VF, vec(0.0, 0.0, 1.0), nat(DOT, view, vec(0.0, 0.0, 1.0))))
        progress = nat(DIV_FF, nat(FCLAMP, self.timer, number(0.0), number(d['seconds'])), number(d['seconds']))
        ghost = nat(ADD_VV, car_location, nat(MUL_VF, nat(NORMAL, level), nat(MUL_FF, progress, number(d['distance']))))
        if self.hitboxes:
            self.ghost_box(s, ghost, (80, 220, 255))
        else:
            s.add(let(self.slot(0), ghost))
        # Scratch 0 now holds the ghost centre.
        self.with_ghost_car(s, 'movecar',
                            self.invoke(self.ghost_car, 'Engine.Actor.SetHidden', FALSE),
                            self.invoke(self.ghost_car, 'Engine.Actor.SetLocation', self.slot(0),
                                        returns='Engine.Actor.SetLocation.ReturnValue'),
                            self.invoke(self.ghost_car, 'Engine.Actor.SetRotation', self.target,
                                        returns='Engine.Actor.SetRotation.ReturnValue'))
        if self.hitboxes:
            # Outline on the car itself for comparison.
            self.car_box(s, car_location, (235, 235, 235))

        self.hud(s)
        s.mark('end')
        return s

    def accuracy_text(self):
        # Average accuracy over finished ghosts (0 before the first one).
        return cast(INT_TO_STRING, nat(DIV_II, self.accuracy_sum, nat(0xfa, self.done, integer(1))))

    def panel(self, s):
        s.add(self.color(8, 14, 26, 205))
        self.rect(s, self.sx(0.5, -300.0), self.sy(0.42, -20.0), number(600.0), number(140.0))
        s.add(self.color(235, 245, 255))

    def hud(self, s):
        d = self.d
        # Top statistics bar.
        s.add(self.color(8, 14, 26, 200))
        self.rect(s, self.sx(0.5, -420.0), number(18.0), number(840.0), number(78.0))
        s.add(self.color(150, 170, 190))
        self.write(s, self.sx(0.5, -110.0), number(22.0), text('FREEPLAY AERIAL  /  ' + d['label']), 1.0)
        columns = (('SCORE', cast(INT_TO_STRING, self.score)),
                   ('ACCURACY', cat_strings(self.accuracy_text(), '%')),
                   ('COMBO', cast(INT_TO_STRING, self.combo)),
                   ('TARGETS', cat_strings(cast(INT_TO_STRING, self.done), ' / ' + str(TARGETS))))
        for n, (title, figure) in enumerate(columns):
            x = -380.0 + n * 210.0
            s.add(self.color(150, 170, 190))
            self.write(s, self.sx(0.5, x), number(44.0), text(title), 0.9)
            s.add(self.color(80, 220, 255) if title == 'ACCURACY' else self.color(240, 245, 250))
            self.write(s, self.sx(0.5, x), number(62.0), figure, 1.5)
        # Countdown line.
        s.add(self.color(200, 215, 230))
        self.write(s, self.sx(0.5, -110.0), number(104.0),
                   cat_strings('MATCH GHOST ', cast(INT_TO_STRING, nat(ADD_II, self.done, integer(1))), '  IN ',
                               cast(FLOAT_TO_STRING, self.timer), ' s'), 1.1)
        # Points popup for the ghost that just finished.
        s.unless(nat(GREATEREQ_II, self.done, integer(1)), 'nopopup')
        s.unless(nat(GREATER_FF, self.timer, number(d['seconds'] - 0.8)), 'nopopup')
        s.add(self.color(8, 14, 26, 200))
        self.rect(s, self.sx(0.08), self.sy(0.38), number(150.0), number(70.0))
        s.add(self.color(80, 220, 255))
        s.unless(nat(GREATEREQ_II, self.combo, integer(1)), 'misspoints')
        self.write(s, self.sx(0.08, 14.0), self.sy(0.38, 8.0), cat_strings('+', cast(INT_TO_STRING, self.hit_points())), 1.8)
        s.jump('popuptext')
        s.mark('misspoints')
        self.write(s, self.sx(0.08, 14.0), self.sy(0.38, 8.0), cat_strings('+', cast(INT_TO_STRING, self.miss_points())), 1.8)
        s.mark('popuptext')
        s.add(self.color(200, 215, 230))
        self.write(s, self.sx(0.08, 14.0), self.sy(0.38, 44.0), cat_strings(cast(INT_TO_STRING, self.last_accuracy), '% match'), 0.9)
        s.mark('nopopup')
        self.stick(s)
        # Instructions.
        s.add(self.color(8, 14, 26, 190))
        self.rect(s, self.sx(0.5, -330.0), self.sy(1.0, -54.0), number(660.0), number(34.0))
        s.add(self.color(210, 220, 232))
        self.write(s, self.sx(0.5, -316.0), self.sy(1.0, -48.0),
                   text('Match each approaching ghost as it reaches your car. Use your normal aerial controls.'), 0.9)

    def stick(self, s):
        """Suggested input panel: target stick (cyan) and live stick (white)."""
        import math
        radius = 58.0
        cx, cy = 0.5, 0.2  # fractions of the screen
        s.add(self.color(8, 14, 26, 200))
        self.rect(s, self.sx(cx, -110.0), self.sy(cy, -92.0), number(220.0), number(200.0))
        s.add(self.color(210, 220, 232))
        self.write(s, self.sx(cx, -66.0), self.sy(cy, -88.0), text('SUGGESTED INPUT'), 0.9)
        s.add(self.color(140, 160, 180))
        points = [(math.cos(a * math.pi / 12) * radius, math.sin(a * math.pi / 12) * radius) for a in range(25)]
        for (x1, y1), (x2, y2) in zip(points, points[1:]):
            s.add(self.line(self.sx(cx, x1), self.sy(cy, y1 + 6.0), self.sx(cx, x2), self.sy(cy, y2 + 6.0)))
        s.add(self.line(self.sx(cx, -radius), self.sy(cy, 6.0), self.sx(cx, radius), self.sy(cy, 6.0)))
        s.add(self.line(self.sx(cx), self.sy(cy, 6.0 - radius), self.sx(cx), self.sy(cy, 6.0 + radius)))
        # Needed rotation, expressed in the car's own frame.
        self.target_axes(s)
        self.car_axes(s)
        forward_error = nat(SUB_VV, self.slot(0), self.slot(1))
        pitch = nat(DOT, forward_error, self.slot(3))    # + = nose up
        yaw = nat(DOT, forward_error, self.slot(2))      # + = nose right
        roll = nat(DOT, self.slot(4), self.slot(2))      # + = roll right

        def dot(x, y, rgb, size):
            s.add(self.color(*rgb))
            self.rect(s, nat(SUB_FF, self.sx(cx), number(size / 2)) if x is None else
                      nat(ADD_FF, self.sx(cx, -size / 2), nat(MUL_FF, nat(FCLAMP, x, number(-1.0), number(1.0)), number(radius))),
                      nat(ADD_FF, self.sy(cy, 6.0 - size / 2), nat(MUL_FF, nat(FCLAMP, y, number(-1.0), number(1.0)), number(radius))),
                      number(size), number(size))
        # Stick forward (screen up) pitches the nose down, so screen Y = -pitch.
        dot(nat(MUL_FF, yaw, number(2.0)), nat(MUL_FF, pitch, number(-2.0)), (80, 220, 255), 14.0)
        dot(self.input('Yaw'), self.input('Pitch'), (245, 245, 245), 10.0)
        s.add(self.color(80, 220, 255))
        self.write(s, self.sx(cx, -96.0), self.sy(cy, 74.0), text('o Suggested'), 0.8)
        s.add(self.color(245, 245, 245))
        self.write(s, self.sx(cx, 16.0), self.sy(cy, 74.0), text('o You'), 0.8)
        # Air roll hint when the roof is far off.
        s.unless(nat(GREATER_FF, nat(ABS, roll), number(0.45)), 'noroll')
        s.add(self.color(255, 210, 90))
        s.unless(nat(GREATER_FF, roll, number(0.0)), 'rollleft')
        self.write(s, self.sx(cx, -40.0), self.sy(cy, 90.0), text('AIR ROLL RIGHT'), 0.8)
        s.jump('noroll')
        s.mark('rollleft')
        self.write(s, self.sx(cx, -40.0), self.sy(cy, 90.0), text('AIR ROLL LEFT'), 0.8)
        s.mark('noroll')


def cat_strings(*parts):
    items = [text(p) if isinstance(p, str) else p for p in parts]
    out = items[0]
    for item in items[1:]:
        out = nat(CONCAT, out, item)
    return out


# ---------------------------------------------------------------- package
def build_changes(package, engine, core, difficulty, body='octane', hitboxes=True):
    check_core_natives(core)
    merged = add_imports(package, engine)
    s = Symbols(merged)
    index = s['HUDBase_TA.DrawHUD']
    raw = merged.object_data(merged.exports[index - 1])
    memory, size = struct.unpack_from('<II', raw, 40)
    stock = raw[48:48 + size]
    if not stock.endswith(b'\x04\x0b\x4c') or MARKER.encode() in raw:
        raise ValueError('Unsupported or already-patched HUD draw callback.')
    program = Trainer(s, difficulty, body, hitboxes).build()
    program.add(bytes_code(b'\x04\x0b\x4c'))
    code = program.finish(memory - 3)
    if memory - 3 + code.memory > 0xffff:
        raise ValueError('Aerial trainer script is too large.')
    changed = bytearray(raw[:48] + stock[:-3] + code.data + raw[48 + size:])
    struct.pack_into('<II', changed, 40, memory - 3 + code.memory, size - 3 + len(code.data))
    return merged, {index: bytes(changed)}, code


def build(source, output, keys, work, difficulty='hard', body='octane', hitboxes=True):
    """Write a patched copy of TAGame.upk to output; the source is untouched."""
    import rl_upk_editor as u
    import native_avatar as avatar
    if difficulty not in DIFFICULTIES or body not in BODIES:
        raise ValueError('Unknown aerial trainer option.')
    provider = u.DecryptionProvider(str(keys))
    source, work = Path(source), Path(work)
    work.mkdir(parents=True, exist_ok=True)
    plain = work / 'trainer.plain'
    u.unpack_package(str(source), str(plain), provider)
    package = u.parse_decrypted_package(plain)
    engine_plain, core_plain = work / 'engine.plain', work / 'core.plain'
    u.unpack_package(str(source.with_name('Engine.upk')), str(engine_plain), provider)
    u.unpack_package(str(source.with_name('Core.upk')), str(core_plain), provider)
    merged, changes, code = build_changes(package, u.parse_decrypted_package(engine_plain),
                                          u.parse_decrypted_package(core_plain), difficulty, body, hitboxes)
    data = bytearray(merged.file_bytes)
    for i, raw in changes.items():
        e = merged.exports[i - 1]
        e.serial_offset = len(data)
        e.serial_size = len(raw)
        data += raw
    table = b''.join(u.serialize_export_entry(e, merged.summary) for e in merged.exports)
    if len(table) != merged.summary.depends_offset - merged.summary.export_offset:
        raise ValueError('Aerial trainer export table size changed.')
    data[merged.summary.export_offset:merged.summary.depends_offset] = table
    u.build_reencrypted_package(source, bytes(data), provider, Path(output))
    from map_merge import _stock_header_layout
    _stock_header_layout(source, Path(output), provider)
    check = work / 'trainer.check'
    u.unpack_package(str(output), str(check), provider)
    if check.read_bytes()[merged.summary.name_offset:] != data[merged.summary.name_offset:]:
        raise ValueError('Aerial trainer byte roundtrip failed.')
    return dict(applied=avatar.digest(output), original=avatar.digest(source), script=len(code.data))


GENERATOR = 'v5'


def settings(raw):
    enabled = raw.get('enabled', False)
    difficulty = raw.get('difficulty', 'hard')
    body = raw.get('ghostBody', 'octane')
    hitboxes = raw.get('hitboxes', True)
    if type(enabled) is not bool or type(hitboxes) is not bool or difficulty not in DIFFICULTIES or body not in BODIES:
        raise ValueError('Invalid aerial trainer settings.')
    return dict(enabled=enabled, difficulty=difficulty, body=body, hitboxes=hitboxes)


def restore(state, token=None):
    # Same journal format as appearance (whole-package before/after hashes with
    # verified backups), so its checked restore is reused as is.
    import appearance
    appearance.restore(state, token)


def prepare(args):
    """Install the trainer for one game session; the watcher restores on exit."""
    import hashlib
    import os
    import shutil
    import subprocess
    import tempfile
    import time
    import uuid
    import native_avatar as avatar

    def sha(data):
        return hashlib.sha256(data).hexdigest()
    def closed():
        if avatar.running():
            raise ValueError('Close Rocket League before preparing the aerial trainer.')
    closed()
    state = Path(args.state)
    if (state / 'session.json').exists():
        avatar.restore_coordinated(state)
    config = settings(json.loads(args.config.read_text('utf-8')) if args.config and args.config.exists() else {})
    if not config['enabled']:
        return 'Aerial trainer is off.'
    cooked = (args.game / 'TAGame/CookedPCConsole').resolve()
    source = cooked / 'TAGame.upk'
    if source.is_symlink():
        raise ValueError('The game package is redirected.')
    state.mkdir(parents=True, exist_ok=True)
    before = source.read_bytes()
    prepared = state / 'prepared'
    prepared.mkdir(exist_ok=True)
    variant = '%s-%s-%s' % (config['difficulty'], config['body'], 'boxes' if config['hitboxes'] else 'noboxes')
    cached = prepared / ('%s-%s-%s.upk' % (sha(before)[:24], variant, GENERATOR))
    if not cached.exists():
        for old in prepared.glob('*.upk'):
            old.unlink(missing_ok=True)
        with tempfile.TemporaryDirectory(prefix='trainer-', dir=state) as folder:
            work = Path(folder)
            staged = work / 'TAGame.upk'
            shutil.copyfile(source, work / 'source.upk')
            # Engine.upk and Core.upk are read next to the source for symbols.
            for name in ('Engine.upk', 'Core.upk'):
                shutil.copyfile(cooked / name, work / name)
            build(work / 'source.upk', staged, args.keys, work / 'build', config['difficulty'],
                  config['body'], config['hitboxes'])
            avatar.atomic(cached, staged.read_bytes())
    after = cached.read_bytes()

    token = uuid.uuid4().hex
    ready = state / ('ready-' + token)
    command = [sys.executable] if getattr(sys, 'frozen', False) else [sys.executable, str(Path(avatar.__file__).resolve())]
    command += ['--watch', '--state', str(state), '--parent', str(args.parent), '--ready', str(ready), '--token', token]
    watcher = subprocess.Popen(command, creationflags=0x08000000, stdin=subprocess.DEVNULL,
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    for _ in range(200):
        if ready.exists():
            break
        if watcher.poll() is not None:
            raise ValueError('Aerial trainer recovery could not start.')
        time.sleep(.05)
    else:
        watcher.terminate()
        raise ValueError('Aerial trainer recovery did not become ready.')
    backup = state / 'backups' / sha(before)
    if not backup.exists():
        avatar.atomic(backup, before)
    if sha(backup.read_bytes()) != sha(before):
        raise ValueError('Aerial trainer backup verification failed.')
    record = dict(name='TAGame.upk', offset=0, size=len(after), before=sha(before), after=sha(after))
    avatar.atomic(state / 'session.json', json.dumps(dict(kind='aerialTrainer', cooked=str(cooked), token=token,
                                                          changes=[record])).encode())
    try:
        closed()
        if source.read_bytes() != before:
            raise ValueError('The game package changed during preparation.')
        avatar.atomic(source, after)
        if sha(source.read_bytes()) != sha(after):
            raise ValueError('Installed aerial trainer failed verification.')
    except Exception:
        restore(state, token)
        raise
    return 'Aerial trainer ready (%s, %s ghost). Enter Freeplay to start; originals restore after game exit.' % (
        DIFFICULTIES[config['difficulty']]['label'], BODIES[config['body']]['label'])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--keys', type=Path, required=True)
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument('--difficulty', default='hard', choices=sorted(DIFFICULTIES))
    parser.add_argument('--body', default='octane', choices=sorted(BODIES))
    parser.add_argument('--no-hitboxes', action='store_true')
    args = parser.parse_args()
    print(json.dumps(build(args.source, args.output, args.keys, args.work, args.difficulty,
                           args.body, not args.no_hitboxes)))


if __name__ == '__main__':
    main()
