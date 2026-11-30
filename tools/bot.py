r"""Play a level to its end, and keep the movie: a bot for reaching code.

The corpus and `tools/discover.py` reach the start of levels. What lies
deeper -- every neighbour saved, the exit, a boss, the levels after -- is code
no generated session gets to, and the only way there is to play. This does,
against the ROM in `zamn_bot_host` (`src/bot_host.c`), so what it writes is a
movie the game really plays.

How it plays:

  * **Where to go.** The level's own tiles, read from WRAM as `$80:AE14` reads
    them -- the row table at `$7E:4328`, the attribute table at `[$BA]` -- and
    the player's own 3x2-tile box. A distance field is flooded back from the
    goal, so every step is "downhill", and it is flooded again when the tiles
    change (a door opened) or the goal moves (a neighbour walking).
  * **What to go to.** The nearest neighbour still waiting (`$7E:605A` not
    `$80`), at its placement, and once set out for it is kept unless another
    is a good deal nearer; with none left, the exit door, the record with
    collide id `$37`, which does not come while the player stands where it
    goes, so the player walks off somewhere near by till it does. A
    neighbour behind a locked door is gone to through it
    when a key is held (`$7E:1D0C`, item slot 0), and when none is, the
    nearest key on the ground (object type `$08`) is fetched first.
  * **Walls.** A direction held for four steps without the player moving is
    a wall the plan did not see: the player slides along it, one way and
    then the other, and goes back to the plan.
  * **Fighting.** An enemy (`HOSTILE`) on a line with the player -- across,
    up and down or either diagonal, the eight ways a shot flies -- in range
    and with no wall between, is turned to and shot at, and fire is tapped
    only then: shots are ammo, and
    a squirt gun fired at nothing is empty before level 1 is over. One
    coming, within `ENGAGE` and off every line, is stepped onto a line with.
    What it is is its thread's collision handler (`$7E:1300`), and that
    chooses the weapon: a werewolf dies of `SILVER`'s first shot, a chainsaw
    maniac is staggered and mostly killed by one rocket, anything else gets
    the squirt gun, and the bazooka if it is still there after `ESCALATE`
    frames of it. One nearer
    than `TOO_CLOSE` and off the line is walked away from, and so is anything
    close while there is nothing to shoot with. Something shot at for `FUTILE`
    frames without moving is let be.
  * **Not being touched.** What hurts a player is what `$80:F7F7`'s table
    sends to a hurt path (`TOUCH`), and turning to shoot one is a step towards
    it: nearer than `HARD_CLOSE`, it is walked away from even when it is on a
    line. A slime's glob (`DODGE`) is kept away from, since where it lands
    holds a player fast; held fast (state `$0C` on the player's page), left
    and right are shaken in turn, which `$80:D468` lets go of at the third.
  * **A kit.** A player who got to level 30 by playing has more than a new
    game's squirt gun. Unless `--no-kit`, the squirt gun, the bazooka,
    `SILVER` and every item are poked in at `PLAY_FROM`, to the most the game
    lets anyone carry; only three weapons, since B steps only forwards
    through the loaded ones. The pokes are written into the movie's comment, and a replay
    (`zamn.exe`, `zamn_cosim verify`) wants them too.
  * **Hedges.** One on the way is shot with the bazooka once the player is
    square in line with it, or it is the next step; one that four rockets
    leave standing is planned round. The bazooka is kept up a few seconds
    after, since hedges come in rows.
  * **Arms.** Weapons lying on the ground (object types whose collide id,
    `$80:CA30`, is a weapon's, `$0C-$19`) are fetched before anything else
    while the ammo is low, and taken on the way when near. So are first-aid
    kits. With the selected weapon (`$7E:1CBC`) empty and another one loaded,
    B is tapped to change.
  * **Backing up.** A checkpoint every `CHECK` frames. Losing a life, losing
    health fast, a neighbour lost or no progress for a long while sends it back
    one or more checkpoints, with its random choices changed. Repeated failure
    at one place backs up further, and in the end accepts the loss.

    python tools\bot.py "Zombies Ate My Neighbors.sfc" out --level 1
        [--levels 1] [--seed 0] [--max-frames 40000]

Writes `out\levelNN.zmv` after each level finished (and `out\partial.zmv`
when it gives up), and says on stdout what happened.
"""
import argparse
import collections
import heapq
import os
import random
import struct
import subprocess
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HOST = os.path.join(REPO, 'build', 'zamn_bot_host.exe')

B, Y, SELECT, START = 1, 2, 4, 8
UP, DOWN, LEFT, RIGHT = 16, 32, 64, 128
A, X = 256, 512

PLAY_FROM = 1560  # `movies/level1.zmv`'s way in, as `tools/discover.py` takes it

W_PLAYER_A_RECORD = 0x00D2
W_HEALTH = 0x1CB8
W_LIVES = 0x1D4C
W_LEFT = 0x1D52          # neighbours left, BCD
W_SAVED = 0x1F9C         # neighbours each player saved, BCD
W_LEVEL = 0x1E7C
W_ACTORS, ACTOR_STRIDE, ACTORS = 0x185E, 0x14, 32
W_VICTIM_X, W_VICTIM_COUNT, W_VICTIM_STATE, W_VICTIM_THREAD = 0x6DF4, 0x6E30, 0x605A, 0x609A
W_ROW_TABLE = 0x4328
W_OBJECT_X, W_OBJECT_Y, W_OBJECT_TYPE, W_OBJECT_STATE = 0x6D02, 0x6D48, 0x1F0A, 0x1EC4
OBJECTS = 35
OBJECT_KEY = 0x08
OBJECT_COLLIDE_IDS = 0x00CA30  # bank $80, a word an object type
W_WEAPON = 0x1CBC        # the selected weapon, $FFFF for none
W_AMMO = 0x1CCC          # 14 BCD counters, the weapons'
WEAPONS = 14
WEAPON_IDS = range(0x0C, 0x0C + WEAPONS)
KIT_ID = 0x28            # item slot 7
LOW_AMMO = 60            # fewer shots than this, all weapons together: go for more
ARMS_NEAR = 24           # a pickup this few steps out of the way is taken
LOW_HEALTH = 6           # this or less (of 10): a first-aid kit anywhere is gone for
PICKUP_PATIENCE = 300   # frames without getting nearer, and a pickup is let be
PICKUPS = ('weapon', 'first-aid kit')  # goals that are only on the way
W_KEYS = 0x1D0C          # item slot 0, BCD
W_KITS = 0x1D1A          # item slot 7, the first-aid kits
W_ITEM = 0x1CC0          # the selected item
KIT_SLOT = 7
DOOR_ID = 0x37
ATTR_SOLID = 0x0001
# What the walk tests a tile ahead of an up or down step for (`$80:E8D3`,
# `$80:E943`, `$80:E9B3`): a door a key opens, one a skeleton key opens, and
# one that breaks open for anybody walking into it.
ATTR_DOOR_MASK = 0x8B38
ATTR_DOOR, ATTR_DOOR_B, ATTR_BREAKS = 0x0010, 0x8008, 0x0020
OPEN, WATER, BREAKS, DOOR, BLAST, SOLID = range(6)
# A cell's steps: a door spends a key, a hedge a rocket. Swimming is slow,
# nothing can be fired in the water, and the shore lets a player out only
# here and there: on level 18 most of the hits came while swimming.
COST = (1, 12, 8, 40, 30, None)
# What stops a bazooka's shot and is broken by it (`port/shot5.h`): bit 1 and
# any of bits 4-6, and not bit 2, which stops it with nothing broken. Hedges
# are `$2043`; a hedge's block opens to its pair as a door's does.
BAZOOKA = 5
BLAST_AHEAD = 6  # cells along the way a hedge is shot at from
HEDGE_ROCKETS = 4  # rockets spent on a hedge still standing, and it is gone round
# The bazooka's shot for player one, a pair a way (up, up-right, ... up-left
# as 1-8): where it is first put from the player (`$81:EE23`, the side's
# table at `$81:EDAF`) and its step a frame (`$81:EDFF`).
SHOT5_MOUTH = [(0, 0), (0, -2), (6, -3), (8, -3), (18, 3), (0, 6), (-18, 3), (-4, -3), (-7, -3)]
SHOT5_STEP = [(0, 0), (0, -4), (2, -2), (3, 0), (2, 2), (0, 3), (-2, 2), (-4, 0), (-2, -2)]
ROCKET_FRAMES = 64  # as far as a rocket is followed
FACE_WAY = {UP: 1, UP | RIGHT: 2, RIGHT: 3, DOWN | RIGHT: 4, DOWN: 5,
            DOWN | LEFT: 6, LEFT: 7, UP | LEFT: 8}
NUDGE = 16  # pixels across its way a player steps to put a rocket on a hedge
ATTR_WATER_MASK, ATTR_WATER = 0x8B39, 0x0101
# A trampoline is a tile with bits 0 and 3 in a solid frame (`$0009` in
# `$0203`s, the walk's reaction `$0200`, `$80:E74F`); the `$80xx` tiles with
# bit 3 are doors a skeleton key opens, and `$010B` is the water's edge.
# Walked into, the player bounces onto its middle (`tile_search`, `$80:DFAC`),
# and the way held when the wait on it is over is jumped (`$80:E035`): to the
# point 64 pixels off that way if that tile is another trampoline, else to
# the one 104 off (`$80:E27D`), and not at all where that is solid ground
# that is not water (`$80:E11B`). A jump goes one way only, so the floods
# have a direction: to the goal for the way there, from the player for what
# can be reached.
ATTR_TRAMPOLINE_MASK, ATTR_TRAMPOLINE = 0x8109, 0x0009
WALK_REACTION_BITS, TRAMPOLINE_FRAME = 0xCB38, 0x0200
ATTR_BIT3, ATTR_WATER_BIT = 0x0008, 0x0100
JUMP_NEAR, JUMP_FAR = 64, 104
JUMP_COST = 15     # the seventy frames from the push to the landing, as steps
JUMP_PUSH = 60     # frames walking to the spot or pushed in with no bounce: let be
JUMP_FLIGHT = 240  # frames from the first bounce to the landing at the most
Jump = collections.namedtuple('Jump', 'cell push way at mid land')
W_SKELETON_KEYS = 0x1D1E  # item slot 9, what `$80:E943` reads
# The level as 8x8-tile blocks (`$80:ACF6`, `$80:AD0B`): a word a block, in
# the bank at `$A8`, each block row at the offset `$7E:4228` gives; block n
# is 64 tile words at n * 128 from the long pointer at `$AA`.
W_BLOCK_ROWS = 0x4228
BLOCK_MAP_BANK, BLOCK_LIB, BLOCK_BYTES = 0xA8, 0xAA, 128

_roms = {}


def _rom(path):
    if path not in _roms:
        with open(path, 'rb') as f:
            _roms[path] = f.read()
    return _roms[path]

STEP = 4      # frames a choice is held
CHECK = 240   # frames between checkpoints
RING = 200    # checkpoint slots, 1..RING

# Collide ids that hurt. Measured with a probe that logs the ids near the
# player each time health drops: on level 5 the clones, id 3, were within ten
# pixels of six hits in seven. 5 and 6 are the players, $0C-$33 what lies on
# the ground, $37 the exit. Id 1 is not here: on level 5 it is something
# that stands still and takes the squirt gun's shots without end.
HOSTILE = {0x02, 0x03, 0x04, 0x07, 0x08, 0x09, 0x0A, 0x0B}
FUTILE = 120     # frames of shooting at one thing that stays put, and it is let be
AIM_RANGE = 150  # pixels a shot is worth taking at
AIM_SLACK = 10   # how far off the line still counts as on it
TOO_CLOSE = 40   # nearer than this and not on a line: get away
# A shot flies along one of eight ways (`SQUIRT_FACING_MAX`, 16 = 8 facings
# doubled); a diagonal one needs a little more slack and goes less far.
DIAG_SLACK = 12
DIAG_RANGE = 110
ENGAGE = 110     # an enemy this near and off every line is lined up with
LINE_STEP = 6    # about how far a player walks in a step, to judge one by
# Who handles a creature's collisions names it: the far address its thread
# gave `$80:8475`, kept at `$7E:1300` (bank at `$1330`) by the doubled slot.
W_THREAD_HANDLER = 0x1300
WEREWOLF = 0x81AC92   # `$81:ACA8  CMP #$0067 : BEQ`: shot id $67 kills it outright
SILVER = 0x67 - 0x5C  # the weapon slot that fires id $67 (weapon = $5C + slot)
TOUGH = {0x81990B, 0x8196E4}  # the chainsaw maniac, and while it spins
# Neighbours (`$83:A364`, `$83:A264`) and records with no thread handler
# share the enemies' collide id, but are not to be gone out of the way for.
NEIGHBOURS = {0x83A364, 0x83A264}
NOT_FOUGHT = {None, 0} | NEIGHBOURS
ESCALATE = 60    # frames of the squirt gun at one thing alive, and the bazooka
# The ids `$80:F7F7  JSR ($F808,X)` sends to a path that hurts: `$80:F950`
# (3, 4, 9), `$80:F9BE` ($0A), `$80:F979` ($0B), `$80:F9AE` ($34, which holds
# a player fast) and `$80:F999` ($35). Over the first survey's partial levels
# id 3 was within 20 pixels of 528 of the 681 hits.
TOUCH = {0x03, 0x04, 0x09, 0x0A, 0x0B, 0x34, 0x35}
DODGE = {0x36}   # a slime's glob: where it comes down, a player is held fast
DODGE_RANGE = 40
HARD_CLOSE = 24  # a `TOUCH` this near is walked away from, on a line or not
THREAD_PAGES = 0x0082DE  # bank $80: each thread's direct page, by slot
ACTOR_THREAD = 0x0C      # a display record's thread slot, doubled
ACTOR_Z = 0x04           # ...and how high it is off the ground
DP_STATE = 0x70          # the player's state, on the player's page
STATE_STUCK = 0x0C       # held fast: `$80:D465`
W_WEAPONS_A, W_ITEMS_A = 0x1CCC, 0x1D0C
ITEMS, ITEMS_UNUSED = 12, (6, 11)
# The squirt gun, the bazooka and what werewolves die of, and no more: B steps
# only forwards through what has shots (`$80:EA63`), so with three loaded a
# change is one press or two, not up to 13.
KIT_WEAPONS = (0, BAZOOKA, SILVER)
KIT_POKES = (['%d:%x=0999' % (PLAY_FROM, W_WEAPONS_A + 2 * s) for s in KIT_WEAPONS] +
             ['%d:%x=0099' % (PLAY_FROM, W_ITEMS_A + 2 * s) for s in range(ITEMS)
              if s not in ITEMS_UNUSED])


def bcd(v):
    out, m = 0, 1
    while v:
        out += (v & 15) * m
        v >>= 4
        m *= 10
    return out


class Host:
    """`zamn_bot_host`, one command a line."""

    def __init__(self, rom, level, movie=None, until=PLAY_FROM, extra=()):
        movie = movie or os.path.join(REPO, 'movies', 'level1.zmv')
        self.rom_path = rom
        cmd = [HOST, rom, '-m', movie, '--until', str(until)]
        if level is not None:
            cmd += ['--level', str(level)]
        self.p = subprocess.Popen(cmd + list(extra), stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, text=True, bufsize=1)
        self.frame = int(self._read())

    def _read(self):
        line = self.p.stdout.readline().strip()
        if not line.startswith('ok'):
            raise RuntimeError('host: %r' % line)
        return line[3:]

    def cmd(self, *lines):
        self.p.stdin.write(''.join(l + '\n' for l in lines))
        self.p.stdin.flush()
        return [self._read() for _ in lines]

    def run(self, n, pad1, pad2=0):
        self.frame = int(self.cmd('run %d %x %x' % (n, pad1, pad2))[0])

    def save(self, k):
        self.cmd('save %d' % k)

    def load(self, k):
        self.frame = int(self.cmd('load %d' % k)[0])

    def write(self, path, comment=''):
        self.cmd('write %s %s' % (path, comment))

    def close(self):
        try:
            self.cmd('quit')
        except Exception:
            pass
        self.p.wait()


class Ram:
    """The parts of WRAM a step reads, fetched in one round trip."""

    RANGES = [(0x0000, 0x0100), (0x0100, 0x0C00), (0x1300, 0x0060), (0x185E, 0x0280),
              (0x1C00, 0x0400), (0x6000, 0x0E40)]  # 0x1EC4.. and 0x6D02.. inside

    def __init__(self, host):
        got = host.cmd(*['peek %x %x' % r for r in self.RANGES])
        self.mem = {}
        for (a, n), h in zip(self.RANGES, got):
            self.mem[a] = (n, bytes.fromhex(h))

    def b(self, addr):
        for a, (n, d) in self.mem.items():
            if a <= addr < a + n:
                return d[addr - a]
        raise KeyError(hex(addr))

    def w(self, addr):
        return self.b(addr) | self.b(addr + 1) << 8


class Level:
    """The tiles, as `$80:AE14` reads them, and which player boxes fit."""

    def __init__(self, host, blast_ok=False):
        self.blast_ok = blast_ok  # a bazooka with shots: hedges are a way
        zp = bytes.fromhex(host.cmd('peek 0 100')[0])
        self.stride = struct.unpack_from('<H', zp, 0xB2)[0]
        attrs = zp[0xBA] | zp[0xBB] << 8 | (zp[0xBC] & 1) << 16
        rows = struct.unpack('<512H', bytes.fromhex(host.cmd('peek %x 400' % W_ROW_TABLE)[0]))
        n = 1
        while n < 512 and rows[n] == (rows[n - 1] + self.stride) & 0xFFFF:
            n += 1
        self.rows, self.cols = n, self.stride // 2
        base = 0x10000 + rows[0]
        size = self.rows * self.stride
        raw = b''
        while size > 0:  # the host answers at most 0x20000 hex digits a line
            take = min(size, 0x8000)
            raw += bytes.fromhex(host.cmd('peek %x %x' % (base, take))[0])
            base += take
            size -= take
        self.map = struct.unpack('<%dH' % (self.rows * self.cols), raw)
        self.attrs = struct.unpack('<512H', bytes.fromhex(host.cmd('peek %x 400' % attrs)[0]))
        self.key = hash((self.map, blast_ok))
        tile = [[SOLID] * self.cols for _ in range(self.rows)]
        for r in range(self.rows):
            for c in range(self.cols):
                i = self.map[r * self.cols + c] & 0x3FF
                a = self.attrs[i] if i < 512 else ATTR_SOLID
                if not a & ATTR_SOLID:
                    tile[r][c] = OPEN
                elif a & ATTR_WATER_MASK == ATTR_WATER:
                    tile[r][c] = WATER
                elif a & ATTR_DOOR_MASK in (ATTR_DOOR, ATTR_DOOR_B):
                    tile[r][c] = DOOR
                elif a & ATTR_DOOR_MASK == ATTR_BREAKS:
                    tile[r][c] = BREAKS
                elif a & 0x0002 and a & 0x0070 and not a & 0x0004:
                    tile[r][c] = BLAST
        # What stops a shot: anything solid but water, as the tiles are now
        # (a door still shut is a wall to a shot).
        self.wall = [[k > WATER for k in row] for row in tile]
        self.doors_open(host, zp, tile)
        # A cell is the box at it, columns c..c+2 and rows r..r+1, and is the
        # worst of its six tiles.
        self.kind = [[max(tile[r + dy][c + dx] for dy in (0, 1) for dx in (0, 1, 2))
                      if r + 1 < self.rows and c + 2 < self.cols else SOLID
                      for c in range(self.cols)] for r in range(self.rows)]
        self.open = [[k <= WATER for k in row] for row in self.kind]
        self.set_jumps(self.trampolines())

    def trampolines(self):
        """Every jump off a trampoline that lands somewhere open: from the
        open cell nearest it on each side, pushed in square on. A landing on
        another trampoline is not followed."""
        out = []
        for r in range(self.rows):
            for c in range(self.cols):
                a = self.attr(c * 8, r * 8)
                if a is None or a & ATTR_TRAMPOLINE_MASK != ATTR_TRAMPOLINE:
                    continue
                if not any((self.attr((c + dc) * 8, (r + dr) * 8) or 0) & WALK_REACTION_BITS
                           == TRAMPOLINE_FRAME for dc in range(-3, 4) for dr in range(-3, 4)):
                    continue
                mx, my = c * 8 + 4, r * 8 + 4
                lands = []
                for dx in (-1, 0, 1):
                    for dy in (-1, 0, 1):
                        if not dx and not dy:
                            continue
                        t = self.attr(mx + JUMP_NEAR * dx, my + JUMP_NEAR * dy)
                        if t is not None and t & ATTR_BIT3:
                            continue
                        t = self.attr(mx + JUMP_FAR * dx, my + JUMP_FAR * dy)
                        if t is None or (t & ATTR_SOLID and not t & ATTR_WATER_BIT):
                            continue
                        land = self.nearest_open(*self.cell(mx + JUMP_FAR * dx, my + JUMP_FAR * dy), reach=1)
                        if land:
                            lands.append((pad_toward(dx, dy), land))
                for dx, dy in ((0, -1), (0, 1), (-1, 0), (1, 0)):
                    for k in range(1, 8):
                        at = (mx - dx * 8 * k, my - dy * 8 * k)
                        cell = self.cell(*at)
                        if self.is_open(*cell):
                            break
                    else:
                        continue
                    for way, land in lands:
                        if land != cell:
                            out.append(Jump(cell, pad_toward(dx, dy), way, at, (mx, my), land))
        return out

    def set_jumps(self, jumps):
        self.jumps = jumps
        self.jumps_from, self.jumps_to = {}, {}
        for j in jumps:
            self.jumps_from.setdefault(j.cell, []).append(j)
            self.jumps_to.setdefault(j.land, []).append(j)

    def doors_open(self, host, zp, tile):
        """What a door leaves is not the door's tiles alone: it is drawn on a
        wall several tiles thick, and opening it puts the next block of the
        library over the whole 8x8-tile block it is in (`$80:E934  LDA [$28] :
        ORA #$0001`, then `$80:AB5A`). So in a block with a door or a tile
        that breaks, whatever that block opens up is the door."""
        rom = _rom(host.rom_path)
        bank = zp[BLOCK_MAP_BANK]
        lib = zp[BLOCK_LIB] | zp[BLOCK_LIB + 1] << 8 | zp[BLOCK_LIB + 2] << 16
        bcols, brows = self.cols // 8, self.rows // 8
        if bank < 0x80 or lib >> 16 not in (0x7E, 0x7F) or not brows:
            return
        rows = struct.unpack('<%dH' % brows,
                             bytes.fromhex(host.cmd('peek %x %x' % (W_BLOCK_ROWS, 2 * brows))[0]))
        library = None
        for br in range(brows):
            for bc in range(bcols):
                kinds = {tile[br * 8 + i][bc * 8 + j] for i in range(8) for j in range(8)}
                kind = (DOOR if DOOR in kinds else BREAKS if BREAKS in kinds else
                        BLAST if BLAST in kinds else None)
                if kind is None:
                    continue
                at = (bank & 0x7F) * 0x8000 + rows[br] + 2 * bc - 0x8000
                block = ((rom[at] | rom[at + 1] << 8) | 1) & 0x1FF
                if library is None:
                    raw = bytes.fromhex(host.cmd('peek %x %x' % (lib - 0x7E0000, BLOCK_BYTES * 256))[0])
                    library = struct.unpack('<%dH' % (len(raw) // 2), raw)
                if (block + 1) * 64 > len(library):
                    continue
                for i in range(64):
                    a = self.attrs[library[block * 64 + i] & 0x3FF]
                    r, c = br * 8 + i // 8, bc * 8 + i % 8
                    if not a & ATTR_SOLID or a & ATTR_WATER_MASK == ATTR_WATER:
                        if tile[r][c] == SOLID:
                            tile[r][c] = kind
                    elif tile[r][c] in (DOOR, BREAKS, BLAST):
                        tile[r][c] = SOLID  # still wall once it is open

    @staticmethod
    def cell(x, y):
        return (x - 9) >> 3, (y - 8) >> 3

    def clear_shot(self, frm, to):
        """Whether a shot from the player at `frm` reaches `to` along the axis
        they share: some row (or column) of the player's box sees no wall
        between the two."""
        (c0, r0), (c1, r1) = self.cell(*frm), self.cell(*to)
        if abs(r1 - r0) <= abs(c1 - c0):  # across: rows r0, r0+1
            lanes, span = [(r, None) for r in (r0, r0 + 1)], range(min(c0, c1) + 1, max(c0, c1) + 2)
        else:                             # up or down: columns c0..c0+2
            lanes, span = [(None, c) for c in (c0, c0 + 1, c0 + 2)], range(min(r0, r1) + 1, max(r0, r1) + 1)
        for lr, lc in lanes:
            ok = True
            for k in span:
                r, c = (lr, k) if lc is None else (k, lc)
                if not (0 <= r < self.rows and 0 <= c < self.cols) or self.wall[r][c]:
                    ok = False
                    break
            if ok:
                return True
        return False

    def attr(self, x, y):
        """The attributes of the tile under a pixel, as `$80:AF2D` finds it."""
        c, r = x >> 3, y >> 3
        if not (0 <= r < self.rows and 0 <= c < self.cols):
            return None
        i = self.map[r * self.cols + c] & 0x3FF
        return self.attrs[i] if i < 512 else ATTR_SOLID

    def rocket(self, pos, face):
        """Where a rocket fired from `pos` facing `face` breaks a tile, as
        `port/shot5.h` flies it: tested first where the player stands, then
        from the mouth of the weapon, a step a frame. A tile with bit 2 (or
        the level's edge) stops it with nothing broken, bit 1 with any of bits
        4-6 is broken, bit 1 alone is flown over for sixty frames at most.
        The tile's (column, row), or None."""
        way = FACE_WAY[face]
        a = self.attr(pos[0], pos[1])
        if a is None or a & 0x0004:
            return None
        mx, my = SHOT5_MOUTH[way]
        sx, sy = SHOT5_STEP[way]
        x, y = pos[0] + mx, pos[1] - 2 + my
        over = 60
        for _ in range(ROCKET_FRAMES):
            x, y = x + sx, y + sy
            a = self.attr(x, y)
            if a is None or a & 0x0004:
                return None
            if a & 0x0002:
                if a & 0x0070:
                    return x >> 3, y >> 3
                over -= 1
                if not over:
                    return None
        return None

    def clear_line(self, frm, to):
        """`clear_shot`, and on a diagonal: no wall tile under the line from
        the middle of the player's box to the thing, a point every 4 pixels."""
        dx, dy = to[0] - frm[0], to[1] - frm[1]
        if min(abs(dx), abs(dy)) <= AIM_SLACK:
            return self.clear_shot(frm, to)
        n = max(abs(dx), abs(dy)) // 4
        for i in range(1, n):
            x, y = frm[0] + 3 + dx * i // n, frm[1] + dy * i // n
            r, c = y >> 3, x >> 3
            if not (0 <= r < self.rows and 0 <= c < self.cols) or self.wall[r][c]:
                return False
        return True

    def is_open(self, c, r):
        return 0 <= r < self.rows and 0 <= c < self.cols and self.open[r][c]

    def nearest_open(self, c, r, reach=6):
        best = None
        for dr in range(-reach, reach + 1):
            for dc in range(-reach, reach + 1):
                if self.is_open(c + dc, r + dr):
                    d = dc * dc + dr * dr
                    if best is None or d < best[0]:
                        best = (d, (c + dc, r + dr))
        return best[1] if best else None

    def passable(self, c, r, doors):
        if not (0 <= r < self.rows and 0 <= c < self.cols):
            return False
        k = self.kind[r][c]
        return k <= BREAKS or (doors and k == DOOR) or (self.blast_ok and k == BLAST)

    def flood(self, goal, doors=False, forward=False):
        """Cost to `goal` from every cell that reaches it, eight ways and no
        corner cutting, at what `COST` says each cell is worth; door cells
        only when `doors` lets the flood cross them. `forward`: the cost from
        `goal` instead, which only the jumps make different."""
        dist = {goal: 0}
        heap = [(0, goal)]
        while heap:
            d0, (c, r) = heapq.heappop(heap)
            if d0 > dist[(c, r)]:
                continue
            for dc in (-1, 0, 1):
                for dr in (-1, 0, 1):
                    if not dc and not dr:
                        continue
                    n = (c + dc, r + dr)
                    if not self.passable(*n, doors):
                        continue
                    if dc and dr and not (self.passable(c + dc, r, doors) and
                                          self.passable(c, r + dr, doors)):
                        continue
                    d = d0 + COST[self.kind[n[1]][n[0]]]
                    if d < dist.get(n, 1 << 30):
                        dist[n] = d
                        heapq.heappush(heap, (d, n))
            for j in (self.jumps_from if forward else self.jumps_to).get((c, r), ()):
                n = j.land if forward else j.cell
                if d0 + JUMP_COST < dist.get(n, 1 << 30):
                    dist[n] = d0 + JUMP_COST
                    heapq.heappush(heap, (dist[n], n))
        return dist


def object_collide_ids(rom):
    """Object type (doubled, as `$7E:1F0A` holds it) to the collide id its
    record is given."""
    at = OBJECT_COLLIDE_IDS - 0x8000
    return {2 * i: struct.unpack_from('<H', rom, at + 2 * i)[0] for i in range(30)}


def pad_toward(dc, dr):
    p = 0
    if dc < 0:
        p |= LEFT
    elif dc > 0:
        p |= RIGHT
    if dr < 0:
        p |= UP
    elif dr > 0:
        p |= DOWN
    return p


class Bot:
    def __init__(self, host, rng, log):
        self.h = host
        self.rng = rng
        self.log = log
        self.level = None
        self.plan = None   # ((goal, doors), map key, dist)
        self.reach = None  # ((from, map key), plain, through doors)
        self.skip = set()  # goals given up on
        self.goal_item = None
        self.target = None  # the neighbour set out for
        self.idle = None    # since when there was nothing to go to
        self.wander = None  # where it is going meanwhile
        self.last_goal = None
        self.chosen = None  # (what it depended on, frame, goal, item)
        self.aimed = {}  # (id, x, y) -> frames spent shooting at it there
        self.futile = set()
        self.shoot = False  # what `combat` said: something to fire at
        self.urgent = False  # ...and that getting away comes before all else
        self.blast = None  # the way to face to shoot a hedge on the way
        self.blast_cell = None  # ...and the hedge's cell
        self.blast_shots = {}  # shots at each hedge cell
        self.no_blast = set()  # hedge cells shot at to no effect
        self.jumping = None  # (the jump, since, 'walk', 'push' or 'fly')
        self.no_jump = set()  # (cell, push) that brought no bounce
        self.engaged = None  # (thread slot, since): what is being fought
        self.want = None  # the weapon for it
        self.kinds_seen = set()
        with open(host.rom_path, 'rb') as f:
            rom = f.read()
        self.pickup_ids = object_collide_ids(rom)
        self.pages = struct.unpack_from('<24H', rom, THREAD_PAGES - 0x8000)

    def player(self, ram):
        rec = ram.w(W_PLAYER_A_RECORD)
        if not 0x185E <= rec < 0x185E + ACTOR_STRIDE * ACTORS:
            return None
        return ram.w(rec + 2), ram.w(rec + 6)

    def stuck(self, ram):
        """Held fast where a slime's glob came down."""
        rec = ram.w(W_PLAYER_A_RECORD)
        if not 0x185E <= rec < 0x185E + ACTOR_STRIDE * ACTORS:
            return False
        slot = ram.w(rec + ACTOR_THREAD)
        if slot & 1 or slot >= 2 * len(self.pages):
            return False
        page = self.pages[slot // 2]
        return 0x0100 <= page < 0x0C00 and ram.w(page + DP_STATE) == STATE_STUCK

    def actors(self, ram):
        out = []
        for i in range(ACTORS):
            a = W_ACTORS + i * ACTOR_STRIDE
            flags = ram.w(a)
            if flags & 1:
                out.append((ram.w(a + 0x0E), ram.w(a + 2), ram.w(a + 6), a))
        return out

    def waiting(self, ram):
        """Each neighbour not yet saved, where it is."""
        out = []
        for i in range(min(ram.w(W_VICTIM_COUNT), 64)):
            if ram.b(W_VICTIM_STATE + i) & 0x80:
                continue
            x, y = ram.w(W_VICTIM_X + 4 * i), ram.w(W_VICTIM_X + 4 * i + 2)
            out.append((i, x, y))
        if not out and bcd(ram.w(W_LEFT)):
            # Every one in the table done and some still left: one begun
            # outside it, as the big figure's death on level 8 begins one
            # (`$83:9776`). It is a record with a neighbour's handler.
            for _, x, y, rec in self.actors(ram):
                handler, slot = self.kind(ram, rec)
                if handler in NEIGHBOURS:
                    out.append((100 + slot, x, y))
        return out

    def kind(self, ram, rec):
        """What a display record is: the far address its thread's collisions
        go to (`$80:8475`), and the thread slot, doubled; (None, None) for a
        record with no thread."""
        slot = ram.w(rec + ACTOR_THREAD)
        if slot & 1 or slot >= 2 * len(self.pages):
            return None, None
        return ram.w(W_THREAD_HANDLER + slot) | ram.b(W_THREAD_HANDLER + 0x30 + slot) << 16, slot

    @staticmethod
    def line(dx, dy):
        """The way to face to shoot something `dx, dy` off, if it is on one
        of the eight lines a shot flies along and in range; else None."""
        ax, ay = abs(dx), abs(dy)
        if ay <= AIM_SLACK and ax <= AIM_RANGE:
            return RIGHT if dx > 0 else LEFT
        if ax <= AIM_SLACK and ay <= AIM_RANGE:
            return DOWN if dy > 0 else UP
        if abs(ax - ay) <= DIAG_SLACK and max(ax, ay) <= DIAG_RANGE:
            return pad_toward(dx, dy)
        return None

    @staticmethod
    def off_line(dx, dy):
        """How far something is from the nearest of the eight lines."""
        ax, ay = abs(dx), abs(dy)
        return min(ax, ay, abs(ax - ay) * 0.7)

    def weapon_for(self, kind, slot, loaded):
        """The weapon a creature is best shot with, by what its handler does
        with each shot id: a werewolf's (`$81:ACA8`) dies of `SILVER`'s
        outright, a chainsaw maniac's takes every shot off a stagger meter
        of 15 as well as its health, so the bazooka's 20 a shot both stops it
        and is most of it; and anything else that the squirt gun's one a
        shot has not killed in `ESCALATE` frames gets the bazooka too."""
        if kind == WEREWOLF and loaded[SILVER]:
            return SILVER
        if loaded[BAZOOKA] and (kind in TOUGH or (
                self.engaged and self.engaged[0] == slot and
                self.h.frame - self.engaged[1] >= ESCALATE)):
            return BAZOOKA
        for w in (0, SILVER, BAZOOKA):
            if loaded[w]:
                return w
        return None

    def combat(self, ram, pos):
        """A pad that faces the nearest enemy on a line with the player,
        steps onto a line with one coming, or steps out of the way of one too
        close; None when nothing calls for it. Says in `self.want` which
        weapon what it is after is best shot with."""
        best = None
        close = None
        near = []
        chase = None  # the nearest enemy worth lining up with
        self.shoot = False
        armed = self.ammo(ram) > 0
        loaded = [bcd(ram.w(W_AMMO + 2 * i)) for i in range(WEAPONS)]
        urgent = False  # something about to touch the player, or a glob
        for cid, x, y, rec in self.actors(ram):
            dx, dy = x - pos[0], y - pos[1]
            d = abs(dx) + abs(dy)
            if cid in DODGE:
                if d < DODGE_RANGE * 2:
                    near.append((x, y))
                if d < DODGE_RANGE:
                    urgent = True
                    if close is None or d < close[0]:
                        close = (d, dx, dy)
                continue
            if cid in TOUCH and d < HARD_CLOSE:
                urgent = True
            if (cid not in HOSTILE and cid not in TOUCH) or (cid, x, y) in self.futile:
                continue
            if d < TOO_CLOSE * 2:
                near.append((x, y))
            if d < TOO_CLOSE and (close is None or d < close[0]):
                close = (d, dx, dy)
            if cid not in HOSTILE:
                continue  # kept away from, never shot at
            kind, slot = self.kind(ram, rec)
            if kind not in self.kinds_seen:
                self.kinds_seen.add(kind)
                self.log('frame %d: an enemy handled at %06X, id %02X' % (self.h.frame, kind or 0, cid))
            if kind in NEIGHBOURS:
                continue
            face = self.line(dx, dy)
            # Behind a wall it is out of reach of a shot, and facing it is
            # walking into the wall.
            if face is not None and self.level and not self.level.clear_line(pos, (x, y)):
                face = None
            if face is None:
                if d < ENGAGE and kind not in NOT_FOUGHT and (chase is None or d < chase[0]):
                    chase = (d, dx, dy, kind, slot)
                continue
            if best is None or d < best[0]:
                best = (d, face, (cid, x, y), kind, slot)
        self.urgent = urgent
        self.want = None
        if best and not urgent and (armed or not close):
            self.shoot = armed
            # The same thing in the same place, shot at for long enough, is
            # something the weapon does nothing to. The time adds up across
            # breaks: a campfire (`$82:F330`) a step too near is backed away
            # from between shots, and then faced and walked at again.
            target = best[2]
            self.aimed[target] = self.aimed.get(target, 0) + STEP
            if self.aimed[target] >= FUTILE:
                self.futile.add(target)
            self.engage(best[4])
            self.want = self.weapon_for(best[3], best[4], loaded)
            return best[1]
        if chase and armed and not close and self.level:
            # Coming, and off every line: a step that puts it on one, without
            # going nearer than is safe, and the weapon for it got ready.
            d0, dx, dy, kind, slot = chase
            err0 = self.off_line(dx, dy)
            here = (pos[0], pos[1])
            pick = None
            for dc in (-1, 0, 1):
                for dr in (-1, 0, 1):
                    if not dc and not dr:
                        continue
                    nx, ny = here[0] + LINE_STEP * dc, here[1] + LINE_STEP * dr
                    if not self.level.is_open(*Level.cell(nx, ny)):
                        continue
                    ex, ey = dx - (nx - here[0]), dy - (ny - here[1])
                    nd = abs(ex) + abs(ey)
                    score = self.off_line(ex, ey) + (60 if nd < TOO_CLOSE + 8 else 0)
                    if pick is None or score < pick[0]:
                        pick = (score, pad_toward(dc, dr))
            if pick and pick[0] < err0:
                self.engage(slot)
                self.want = self.weapon_for(kind, slot, loaded)
                return pick[1]
        if close and self.level:
            # On top of the player, where everything is on a line and a shot
            # comes too late: away, to whichever open
            # cell next to the player is furthest from everything near. The
            # chasers here are slower than a player walking.
            here = Level.cell(*pos)
            best_way = None
            for dc in (-1, 0, 1):
                for dr in (-1, 0, 1):
                    if (not dc and not dr) or not self.level.is_open(here[0] + dc, here[1] + dr):
                        continue
                    nx, ny = pos[0] + 8 * dc, pos[1] + 8 * dr
                    score = sum(1.0 / (1 + abs(nx - x) + abs(ny - y)) for x, y in near)
                    if best_way is None or score < best_way[0]:
                        best_way = (score, pad_toward(dc, dr))
            if best_way:
                self.shoot = armed
                return best_way[1]
        return None

    def engage(self, slot):
        """Note what is being fought, and since when: the same thread, for
        whichever of its records."""
        if not self.engaged or self.engaged[0] != slot:
            self.engaged = (slot, self.h.frame)

    def ammo(self, ram):
        """Shots left, all weapons together."""
        return sum(bcd(ram.w(W_AMMO + 2 * i)) for i in range(WEAPONS))

    def lying(self, ram, wanted):
        """Each object on the ground not yet taken whose type `wanted` says yes to."""
        out = []
        for i in range(OBJECTS):
            st = ram.w(W_OBJECT_STATE + 2 * i)
            if st == 0xC000:
                break
            if st & 0x8000 or not wanted(ram.w(W_OBJECT_TYPE + 2 * i)):
                continue
            out.append((i, ram.w(W_OBJECT_X + 2 * i), ram.w(W_OBJECT_Y + 2 * i)))
        return out

    def keys_lying(self, ram):
        return self.lying(ram, lambda t: t == OBJECT_KEY)

    def arms_lying(self, ram):
        # Not a weapon there is nearly as much of as anybody may carry: the
        # kit's are full, and `$80:F87B` would only keep them there.
        def wanted(t):
            cid = self.pickup_ids.get(t)
            return cid in WEAPON_IDS and bcd(ram.w(W_AMMO + 2 * (cid - WEAPON_IDS[0]))) < 900
        return self.lying(ram, wanted)

    def kits_lying(self, ram):
        if bcd(ram.w(W_KITS)) >= 90:
            return []
        return self.lying(ram, lambda t: self.pickup_ids.get(t) == KIT_ID)

    def goal(self, ram, pos):
        """What to go to, where it is, and whether the way may open doors."""
        door = [(x, y) for cid, x, y, _ in self.actors(ram) if cid == DOOR_ID]
        if door:
            return 'door', door[0], False
        left = self.waiting(ram)
        lv = self.level
        here = lv.nearest_open(*Level.cell(*pos), reach=2) or Level.cell(*pos)
        # Two floods from where the player is: without doors and with them.
        if self.reach is None or self.reach[0] != (here, lv.key):
            self.reach = ((here, lv.key), lv.flood(here, forward=True),
                          lv.flood(here, doors=True, forward=True))
        plain, through = self.reach[1], self.reach[2]
        if not left:
            # Everyone saved and no exit in sight: the exit does not come
            # while the player stands where it goes, so after a while the
            # player goes somewhere else near by, and then somewhere else.
            if self.idle is None:
                self.idle = self.h.frame
            if self.h.frame - self.idle < 90:
                return None, None, False
            if self.wander is None or abs(pos[0] - self.wander[0]) + abs(pos[1] - self.wander[1]) < 16:
                ring = sorted(m for m, d in plain.items() if 8 <= d <= 24)
                if not ring:
                    return None, None, False
                c, r = ring[self.rng.randrange(len(ring))]
                self.wander = (c * 8 + 9 + 8, r * 8 + 8 + 4)
            return 'somewhere else, for the exit', self.wander, False
        self.idle = self.wander = None

        def cost(dist, x, y):
            g = lv.nearest_open(*Level.cell(x, y))
            return dist.get(g) if g else None

        def nearest(items, dist):
            best = None
            for i, x, y in items:
                if (i, x, y) in self.skip:
                    continue
                d = cost(dist, x, y)
                if d is not None and (best is None or d < best[0]):
                    best = (d, i, x, y)
            if best:
                self.goal_item = best[1:]
            return best

        self.goal_item = None
        arms = self.arms_lying(ram)
        b = nearest(arms, plain)
        if b and (b[0] <= ARMS_NEAR or self.ammo(ram) < LOW_AMMO):
            # Not the shots in the name: what is gone to is told apart by its
            # name, and a new one each shot is never stuck on.
            return 'weapon %d' % b[1], (b[2], b[3]), False
        b = nearest(self.kits_lying(ram), plain)
        if b and (b[0] <= ARMS_NEAR or ram.w(W_HEALTH) <= LOW_HEALTH):
            return 'first-aid kit %d' % b[1], (b[2], b[3]), False
        b = nearest(left, plain)
        if b:
            # The neighbour already set out for is kept unless another is a
            # good deal nearer: two about as far apart, chosen afresh each
            # second, are gone to by turns and neither is reached.
            kept = [t for t in left if t[0] == self.target and (t[0], t[1], t[2]) not in self.skip]
            if kept:
                k = cost(plain, kept[0][1], kept[0][2])
                if k is not None and b[0] > 0.6 * k:
                    b = (k,) + kept[0]
                    self.goal_item = kept[0]
            self.target = b[1]
            return 'neighbour %d' % b[1], (b[2], b[3]), False
        keys = bcd(ram.w(W_KEYS)) + bcd(ram.w(W_SKELETON_KEYS))
        if keys:
            b = nearest(left, through)
            if b:
                return 'neighbour %d through a door (%d keys)' % (b[1], keys), (b[2], b[3]), True
        b = nearest(self.keys_lying(ram), plain)
        if b:
            return 'key %d' % b[1], (b[2], b[3]), False
        b = nearest(self.keys_lying(ram), through)
        if b and keys:
            return 'key %d through a door' % b[1], (b[2], b[3]), True
        return None, None, False

    def jump_on(self, ram, pos):
        """The next step of a jump off a trampoline: to the spot it is walked
        into from, pushed in until the player is in the air, and then the way
        to go held until they are down away from it. None when it is over,
        or given up and the way is planned without it."""
        j, since, phase = self.jumping
        rec = ram.w(W_PLAYER_A_RECORD)
        z = ram.w(rec + ACTOR_Z)
        now = self.h.frame
        if phase == 'walk':
            # Touching the frame on the way to the spot bounces as well, and
            # the way held then is the way jumped.
            if z:
                phase = 'push'
            elif abs(pos[0] - j.at[0]) + abs(pos[1] - j.at[1]) > 3 and now - since < JUMP_PUSH:
                return pad_toward(j.at[0] - pos[0], j.at[1] - pos[1])
            phase, since = 'push', now
        if phase == 'push':
            if not z:
                if now - since < JUMP_PUSH:
                    self.jumping = (j, since, phase)
                    return j.push
                return self.jump_failed('no bounce')
            phase, since = 'fly', now
        self.jumping = (j, since, phase)
        if not z and abs(pos[0] - j.mid[0]) + abs(pos[1] - j.mid[1]) > 32:
            self.log('frame %d: down at %s' % (now, pos))
            self.jumping = None
            return None
        if now - since >= JUMP_FLIGHT:
            return self.jump_failed('no jump')
        # Held from the first bounce: the way is read when the wait is over.
        return j.way

    def jump_failed(self, why):
        j = self.jumping[0]
        self.log('frame %d: %s off the trampoline at %s from %s; planned without it'
                 % (self.h.frame, why, j.mid, j.cell))
        self.no_jump.add((j.cell, j.push))
        self.jumping = None
        self.level = None
        self.plan = None
        self.reach = None
        self.chosen = None
        return None

    def choose(self, ram, pos):
        self.blast = None
        if self.level is None:
            self.level = Level(self.h, bcd(ram.w(W_AMMO + 2 * BAZOOKA)) > 0)
            # Hedges shot at to no effect are walls.
            for c, r in self.no_blast:
                if self.level.kind[r][c] == BLAST:
                    self.level.kind[r][c] = SOLID
            self.level.set_jumps([j for j in self.level.jumps
                                  if (j.cell, j.push) not in self.no_jump])
            self.level.key = hash((self.level.key, frozenset(self.no_blast),
                                   frozenset(self.no_jump)))
        lv = self.level
        # Choosing floods the level twice, so it is done again only when
        # something it depends on changed, or a second has gone by.
        why = (lv.key, bcd(ram.w(W_LEFT)), ram.w(W_KEYS), ram.w(W_SKELETON_KEYS),
               len(self.keys_lying(ram)),
               len(self.arms_lying(ram)), len(self.kits_lying(ram)),
               any(cid == DOOR_ID for cid, *_ in self.actors(ram)))
        if (self.chosen is None or self.chosen[0] != why or
                self.h.frame - self.chosen[1] >= 60):
            self.chosen = (why, self.h.frame, self.goal(ram, pos), self.goal_item)
        what, at, doors = self.chosen[2]
        self.goal_item = self.chosen[3]
        self.last_goal = None
        if self.jumping:
            self.last_goal = self.goal_item
            pad = self.jump_on(ram, pos)
            if pad is not None:
                return pad, what
        if at is None:
            return 0, what
        g = lv.nearest_open(*Level.cell(*at))
        if g is None:
            return 0, what
        self.last_goal = self.goal_item
        if not self.plan or self.plan[0] != (g, doors) or self.plan[1] != lv.key:
            self.plan = ((g, doors), lv.key, lv.flood(g, doors))
        dist = self.plan[2]
        here = Level.cell(*pos)
        if here == g or abs(pos[0] - at[0]) + abs(pos[1] - at[1]) < 12:
            # On the goal's cell: the last pixels, straight at it.
            return pad_toward(at[0] - pos[0], at[1] - pos[1]), what
        if here not in dist:
            near = lv.nearest_open(*here, reach=2)
            if near is None or near not in dist:
                return pad_toward(at[0] - pos[0], at[1] - pos[1]), what
            return pad_toward(near[0] - here[0], near[1] - here[1]), what
        # A jump off a trampoline from here is the way.
        for j in lv.jumps_from.get(here, ()):
            if j.land in dist and dist[j.land] + JUMP_COST <= dist[here]:
                self.log('frame %d at %s: onto the trampoline at %s, to jump to %s'
                         % (self.h.frame, pos, j.mid, j.land))
                self.jumping = (j, self.h.frame, 'walk')
                pad = self.jump_on(ram, pos)
                if pad is not None:
                    return pad, what
                break
        # Walk downhill, looking a few cells ahead along the descent.
        c = here
        first = None
        for _ in range(3):
            best = None
            for dc in (-1, 0, 1):
                for dr in (-1, 0, 1):
                    n = (c[0] + dc, c[1] + dr)
                    if n in dist and dist[n] < dist[c]:
                        k = (dist[n], abs(dc) + abs(dr))
                        if best is None or k < best[0]:
                            best = (k, n)
            if best is None:
                break
            c = best[1]
            if first is None:
                first = c
        # Looking ahead makes a diagonal of a corner: the way goes left and
        # then up a corridor one cell wide. Pressed from here it pushes into
        # the corner's wall, which lets the player a few pixels in, and from
        # there the way is lost and found again below, without end (level 50).
        # The diagonal is pressed only when its step and both its halves are
        # on the way from here; else the first step's own way.
        ahead = pad_toward(c[0] - here[0], c[1] - here[1])
        if first is not None and ahead & (UP | DOWN) and ahead & (LEFT | RIGHT):
            sc = 1 if c[0] > here[0] else -1
            sr = 1 if c[1] > here[1] else -1
            if not all(m in dist for m in ((here[0] + sc, here[1] + sr),
                                           (here[0] + sc, here[1]),
                                           (here[0], here[1] + sr))):
                c = first
        # A hedge on the way a few cells on is shot at, square on: the
        # bazooka's shot goes the way the player faces. Only from where the
        # way already is in line with it, or it is the next step: lining up
        # off the way walks into whatever the way goes round.
        n = here
        for i in range(BLAST_AHEAD):
            nxt = min(((dist[m], m) for m in
                       ((n[0] + dc, n[1] + dr) for dc in (-1, 0, 1) for dr in (-1, 0, 1))
                       if m in dist and dist[m] < dist[n]), default=None)
            if nxt is None:
                break
            n = nxt[1]
            if lv.kind[n[1]][n[0]] != BLAST:
                continue
            dc, dr = n[0] - here[0], n[1] - here[1]
            if dr == 0 or (dc and i == 0 and lv.kind[here[1]][here[0] + dc] == BLAST):
                self.blast = RIGHT if dc > 0 else LEFT
            elif dc == 0 or i == 0:
                self.blast = DOWN if dr > 0 else UP
            else:
                break  # not yet in line: walk on
            self.blast_cell = n
            if lv.rocket(pos, self.blast):
                return self.blast, what
            # From here the rocket strikes a tile that does not break (a
            # hedge is often a few hedge tiles in a wall that is not): a
            # step across its way to where one would break something, or,
            # with none near, the hedge is gone round.
            face, self.blast = self.blast, None
            across = (1, 0) if face & (UP | DOWN) else (0, 1)
            for off in sorted(range(-NUDGE, NUDGE + 1), key=abs):
                p = (pos[0] + across[0] * off, pos[1] + across[1] * off)
                if off and lv.is_open(*Level.cell(*p)) and lv.rocket(p, face):
                    return pad_toward(across[0] * off, across[1] * off), what
            self.no_blast.add(n)
            self.log('frame %d: no rocket from near %s breaks the hedge at %s; gone round'
                     % (self.h.frame, pos, n))
            self.level = None
            self.plan = None
            break
        return pad_toward(c[0] - here[0], c[1] - here[1]), what


def play_level(host, rng, log, max_frames):
    """Until the level number steps. Returns True if it did."""
    ram = Ram(host)
    start_level = ram.w(W_LEVEL)
    bot = Bot(host, rng, log)
    # Wait for the player: the level card and the load take about 500 frames.
    waited = host.frame
    while bot.player(ram) is None:
        host.run(STEP, 0)
        ram = Ram(host)
        if host.frame - waited > 3000:
            log('no player by frame %d' % host.frame)
            return False
    begin = host.frame
    checkpoints = []  # (slot, frame, lives, health, saved, left)
    next_slot = 1

    def snapshot(r):
        # The last life lost leaves the lives at `$FFFF`: the game is over.
        lives = r.w(W_LIVES)
        return (-1 if lives & 0x8000 else bcd(lives), r.w(W_HEALTH), bcd(r.w(W_SAVED)) + bcd(r.w(W_SAVED + 2)),
                bcd(r.w(W_LEFT)))

    def checkpoint(r):
        nonlocal next_slot
        host.save(next_slot)
        checkpoints.append((next_slot, host.frame) + snapshot(r))
        next_slot = next_slot % RING + 1
        if len(checkpoints) > RING - 1:
            checkpoints.pop(0)

    checkpoint(ram)
    failures = {}  # checkpoint index -> times backed up to it
    accepted_at = 0  # the frame of the last loss accepted
    best_progress = None
    stall_since = host.frame
    fire = 0
    last_what = None
    last_goal = None
    none_since = None
    steps = 0
    aggression = 0.9  # how often a shot on a line beats walking on
    last_pos = last_dir = None
    pushed = slides = slide_left = slide = slid = 0
    held = (None, 0)  # a weapon taken for something is kept up till then
    fired_at = None  # (hedge cell, rockets) when fire was pressed at a hedge
    while host.frame - begin < max_frames and steps < max_frames:
        steps += 1
        ram = Ram(host)
        lives_now = ram.w(W_LIVES)
        if ram.w(W_LEVEL) != start_level and not lives_now & 0x8000:
            if ram.w(W_LEVEL) <= 1 and start_level > 1:
                log('frame %d: back to the start, the game is over' % host.frame)
                return False
            log('level %d left at frame %d' % (start_level, host.frame))
            return True
        pos = bot.player(ram)
        lives, health, saved, left = snapshot(ram)
        cp = checkpoints[-1]
        bad = None
        if lives < 0:
            bad = 'the game is over'
        elif lives < cp[2]:
            bad = 'lost a life'
        elif health + 3 <= cp[3] or (health <= 2 and health < cp[3]):
            bad = 'health %d -> %d' % (cp[3], health)
        elif left < cp[5] and saved == cp[4]:
            bad = 'a neighbour was lost'
        elif host.frame - stall_since > 900:
            bad = 'no progress'
        elif (host.frame - stall_since > PICKUP_PATIENCE and last_what and
              last_what.startswith(PICKUPS)):
            # A pickup is on the way or not worth having: not taken in that
            # long, it is let be, and nothing is undone.
            log('frame %d: %s not taken, let be' % (host.frame, last_what))
            bot.skip.add(bot.last_goal)
            bot.chosen = None
            stall_since = host.frame
            continue
        if bad:
            # The last checkpoint from before the trouble began, and further
            # back each third time the same place fails.
            began = stall_since if bad == 'no progress' else host.frame - 60
            idx = len(checkpoints) - 1
            while idx > 0 and checkpoints[idx][1] > began:
                idx -= 1
            # Never back behind a loss already accepted, or the same loss is
            # met and accepted again without end. A game over may go past it.
            while (bad != 'the game is over' and idx < len(checkpoints) - 1 and
                   checkpoints[idx][1] < accepted_at):
                idx += 1
            n = failures.get(checkpoints[idx][1], 0)
            limit = 30 if bad in ('lost a life',) else 12
            if lives == 0 and health <= 3:
                limit = 40  # one more hit and the game is over
            if bad == 'the game is over':
                limit = 1 << 30
            if n >= limit:
                log('frame %d: %s, accepted after %d tries' % (host.frame, bad, n))
                failures.pop(checkpoints[idx][1], None)
                if bad == 'no progress' and bot.plan:
                    bot.skip.add(last_goal)
                stall_since = host.frame
                # The checkpoints before it stay, so that a game over can
                # still go back past it.
                checkpoint(ram)
                accepted_at = host.frame
                continue
            failures[checkpoints[idx][1]] = n + 1
            low = 0
            if bad != 'the game is over':
                while low < idx and checkpoints[low][1] < accepted_at:
                    low += 1
            idx = max(low, idx - n // 3)
            target = checkpoints[idx]
            del checkpoints[idx + 1:]
            host.load(target[0])
            log('frame %d: %s; back to %d (try %d)' % (host.frame, bad, target[1], n + 1))
            rng.seed(rng.random())
            aggression = rng.choice((0.5, 0.75, 0.9, 1.0))
            bot.level = None
            bot.plan = None
            bot.reach = None
            bot.chosen = None
            bot.aimed = {}
            bot.jumping = None
            stall_since = host.frame
            best_progress = None
            last_what = None
            pushed = slide_left = 0
            last_pos = None
            continue
        if pos is None:
            # Gone through the door, or between lives: nothing to steer, and
            # nothing stuck.
            stall_since = host.frame
            if none_since is None:
                none_since = host.frame
            # Every fourth level ends on a screen with the password on it,
            # which waits for Start. In play Start pauses, so only after a
            # long while with no player.
            if host.frame - none_since > 600 and host.frame % 60 < STEP:
                host.run(2, START)
            host.run(STEP, 0)
            continue
        none_since = None
        if bot.stuck(ram):
            # Held fast: shaken free, left and right in turn. Nothing else
            # does anything, and it is not being stuck in the other sense.
            stall_since = host.frame
            host.run(STEP, LEFT if (host.frame // STEP) & 1 else RIGHT)
            continue
        pad, what = bot.choose(ram, pos)
        last_goal = bot.last_goal
        aim = bot.combat(ram, pos)
        if bot.jumping:
            # Off a trampoline: nothing is fired, and the way is held.
            aim, bot.shoot, bot.urgent = None, False, False
        if aim is not None and (bot.urgent or rng.random() < aggression):
            pad = aim
        if what != last_what:
            log('frame %d at %s: going to %s, %d left' % (host.frame, pos, what, left))
            last_what = what
            best_progress = None
            stall_since = host.frame
        # Out through the door, the level takes 800 frames or more to step:
        # waiting for it is not being stuck.
        if what is None and left == 0:
            stall_since = host.frame
        # Progress is the distance field going down.
        if bot.plan:
            d = bot.plan[2].get(Level.cell(*pos))
            if d is not None and (best_progress is None or d < best_progress):
                best_progress = d
                stall_since = host.frame
        # Held against a wall: slide along it for a few steps, one way and
        # then the other, rather than push. A diagonal tries each of its
        # halves; a straight push each way across it. Not too soon: going
        # under a wall holds the player still for twelve frames or so.
        moved = pos != last_pos
        last_pos = pos
        if slide_left:
            pushed = 0
            slid += 1
            # A slide that is itself against a wall is over.
            slide_left = 0 if slid > 2 and not moved else slide_left - 1
            if slide_left:
                pad = (pad & ~0xF0) | slide
        elif pad & 0xF0 and not moved and (pad & 0xF0) == last_dir and not bot.blast \
                and not bot.jumping:
            pushed += 1
        else:
            pushed = 0
        if not slide_left:
            last_dir = pad & 0xF0
        if not slide_left and pushed >= 4 and not bot.urgent:
            d = pad & 0xF0
            if d & (UP | DOWN) and d & (LEFT | RIGHT):
                ways = [d & (UP | DOWN), d & (LEFT | RIGHT)]
            elif d & (UP | DOWN):
                ways = [LEFT, RIGHT]
            else:
                ways = [UP, DOWN]
            slide = ways[slides % 2]
            slides += 1
            slide_left = 4 + 4 * (slides // 2 % 3)
            slid = pushed = 0
            pad = (pad & ~0xF0) | slide
        fire ^= 1
        if health <= LOW_HEALTH and bcd(ram.w(W_KITS)) and not fire:
            if ram.w(W_ITEM) == KIT_SLOT:
                pad |= X  # the selected item is the first-aid kit
            elif host.frame % 32 < STEP:
                pad |= A  # A steps through the items to it
        # The selected weapon empty and another loaded: B changes it. A hedge
        # to shoot wants the bazooka, an enemy what `combat` says it is best
        # shot with, and anything else the squirt gun, its shots cheapest.
        weapon = ram.w(W_WEAPON)
        loaded = [bcd(ram.w(W_AMMO + 2 * i)) for i in range(WEAPONS)]
        empty = weapon >= WEAPONS or not loaded[weapon]
        want = None
        if bot.blast is not None and loaded[BAZOOKA]:
            want = BAZOOKA
            held = (BAZOOKA, host.frame + 240)
        elif aim is not None and bot.want is not None:
            want = bot.want
            held = (want, host.frame + 120)
        elif weapon == held[0] and host.frame < held[1]:
            want = weapon  # hedges come in rows, werewolves in packs: not put away at once
        elif weapon != 0 and weapon < WEAPONS and loaded[0]:
            want = 0
        if want is not None and weapon != want and not fire:
            pad |= B  # every other step, so that each is a press
        elif empty and bot.ammo(ram) and host.frame % 32 < STEP and not fire:
            pad |= B
        blasting = bot.blast is not None and weapon == BAZOOKA and (pad & 0xF0) == bot.blast
        # A rocket is counted when one is spent: fire held while the last is
        # still in the air spends nothing.
        if fired_at and loaded[BAZOOKA] < fired_at[1]:
            hit = fired_at[0]
            n = bot.blast_shots[hit] = bot.blast_shots.get(hit, 0) + 1
        else:
            n = 0
        fired_at = (bot.blast_cell, loaded[BAZOOKA]) if blasting and fire else None
        host.run(STEP, pad | (Y if fire and (bot.shoot or blasting) else 0))
        if n >= HEDGE_ROCKETS:
            # A hedge that so many rockets leave standing is not one: what
            # is round it is planned round from now on.
            if bot.level:
                c0, r0 = hit
                for r in range(r0 - 3, r0 + 4):
                    for c in range(c0 - 3, c0 + 4):
                        if 0 <= r < bot.level.rows and 0 <= c < bot.level.cols and \
                                bot.level.kind[r][c] == BLAST:
                            bot.no_blast.add((c, r))
                log('frame %d: the hedge at %s stands after %d rockets; gone round' %
                    (host.frame, hit, n))
                bot.level = None
        if bot.level and host.frame % 60 < STEP:
            bot.level = None  # tiles change: doors open
        if host.frame - checkpoints[-1][1] >= CHECK:
            checkpoint(Ram(host))
    log('gave up on level %d at frame %d' % (start_level, host.frame))
    return False


REPLAY = '# replay with:'


def note_pokes(path, pokes):
    """The pokes a replay wants, as comment lines under the first: a movie
    line is read into 256 bytes (`src/analysis/movie.c`), so six a line."""
    with open(path) as f:
        lines = f.read().split('\n')
    notes = [REPLAY + ''.join(' --poke ' + p for p in pokes[i:i + 6])
             for i in range(0, len(pokes), 6)]
    with open(path, 'w') as f:
        f.write('\n'.join(lines[:1] + notes + lines[1:]))


def replay_pokes(path):
    """What `note_pokes` wrote, as arguments for `zamn.exe` or `zamn_cosim`."""
    out = []
    with open(path) as f:
        for line in f:
            if not line.startswith('#'):
                break
            if line.startswith(REPLAY):
                out += line[len(REPLAY):].split()
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('rom')
    ap.add_argument('out')
    ap.add_argument('--level', type=int, default=1)
    ap.add_argument('--levels', type=int, default=1)
    ap.add_argument('--seed', type=int, default=0)
    ap.add_argument('--max-frames', type=int, default=40000)
    # Carry on from a movie this wrote: `--level` is still the level the game
    # was started on, and `--first` the one being played when it ends.
    ap.add_argument('--from', dest='start_from', help='a movie to replay first')
    ap.add_argument('--until', type=int, default=PLAY_FROM,
                    help="the frame to replay it to (the movie's last line)")
    ap.add_argument('--first', type=int, help='the level that movie ends on')
    ap.add_argument('--no-kit', dest='kit', action='store_false',
                    help="play with a new game's squirt gun, not every weapon and item")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    rng = random.Random(a.seed)

    def log(s):
        print(s, flush=True)

    pokes = ' '.join('--poke ' + p for p in KIT_POKES) if a.kit else ''
    if pokes:
        log('the kit, which a replay wants too: %s' % pokes)
    host = Host(os.path.abspath(a.rom), a.level,
                a.start_from and os.path.abspath(a.start_from), a.until,
                pokes.split())
    try:
        first = a.first if a.first is not None else a.level
        for n in range(a.levels):
            level = first + n
            ok = play_level(host, rng, log, a.max_frames)
            name = 'level%02d.zmv' % level if ok else 'partial.zmv'
            path = os.path.abspath(os.path.join(a.out, name))
            host.write(path, 'tools/bot.py --level %d, seed %d; %s' % (
                a.level, a.seed, 'finished level %d' % level if ok else 'gave up'))
            if pokes:
                note_pokes(path, KIT_POKES)
            log('wrote %s' % path)
            if not ok:
                return 1
    finally:
        host.close()
    return 0


if __name__ == '__main__':
    sys.exit(main())
