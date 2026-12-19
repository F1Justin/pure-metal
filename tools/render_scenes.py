#!/usr/bin/env python3
"""Generate original Java 26.4.1 render fixtures with Python 3.10+.

Run python3 tools/render_scenes.py OUTPUT. Copy the resulting renderer.zip
to the datapacks folder of a NEW, disposable flat single-player world with
commands enabled. Seed 5019123, structures off, render distance >= 7.
Use /reload and, if needed, /datapack enable "file/renderer.zip".
Use /gamemode spectator, then /tp @s 0 80 0. Wait for the chunks to load.
Run /function renderer:NAME.
Choose one of open, water, covered, warehouse, shulkers or projection per fresh world.
These functions overwrite blocks near spawn and change time, weather and mode.

For projection, load Gallery.litematic in Litematica. Place it at -48 64 -9.
Turn on schematic blocks, overlays, missing blocks, outlines and sides. Turn
off placement boxes. Keep the placement unbuilt and the camera stationary.
"""
import argparse
import gzip
import json
from pathlib import Path
import struct
import zipfile


def commands(scene, player="@s"):
    yield f"gamemode spectator {player}"
    yield "gamerule minecraft:advance_time false"
    yield "gamerule minecraft:advance_weather false"
    yield "weather clear"
    yield "time set 3000"
    if scene == "projection":
        yield f"tp {player} 0.25 84.5 -38.75 0 12"
        yield "fill -64 63 -64 63 63 63 polished_andesite"
        return
    yield f"tp {player} 0.25 73.5 -38.75 0 15"
    if scene == "shulkers":
        yield "fill -64 63 -64 63 63 63 polished_andesite"
        # Six orientations and three sprites, with two front lids clear to move north.
        for y in range(64, 68):
            for z in range(-12, 32, 4):
                for x in range(-28, 29, 2):
                    block = ("shulker_box", "orange_shulker_box", "cyan_shulker_box")[(x // 2 + y) % 3]
                    side = ("up", "down", "east", "west", "south", "north")[(z // 4 + y) % 6]
                    if z == -12 and y == 67:
                        side = "north"
                    yield f"setblock {x} {y} {z} {block}[facing={side}]"
        return
    if scene == "warehouse":
        yield "fill -64 63 -64 63 63 63 polished_andesite"
        for y in range(64, 68):
            for z in range(-12, 32, 4):
                for x in range(-28, 29, 2):
                    yield f"setblock {x} {y} {z} chest[facing=north]"
        for x in [-31, 31]:
            yield f"fill {x} 64 -18 {x} 69 34 stone_bricks"
        # Include trapped and ender chests and a barrel as controls.
        yield "setblock 1 64 -15 trapped_chest[facing=west]"
        yield "setblock 3 64 -15 ender_chest[facing=north]"
        yield "setblock -3 64 -15 barrel"
    else:
        # Sand falls in a flat world. A solid support keeps the water four blocks deep.
        yield "fill -64 58 -64 63 58 63 stone"
        yield "fill -64 59 -64 63 59 63 sand"
        for y in range(60, 64):
            yield f"fill -64 {y} -64 63 {y} 63 stone outline"
            yield f"fill -63 {y} -63 62 {y} 62 water"
        yield "fill -47 60 25 47 67 29 stone_bricks"
        for x in range(-42, 43, 12):
            yield f"fill {x} 68 26 {x+3} 73 28 white_concrete"
            yield f"fill {x} 74 26 {x+3} 74 28 red_concrete"
        if scene != "open":
            yield "fill -48 60 -15 1 66 9 smooth_stone"
            yield "fill 7 64 -5 17 69 -5 light_blue_stained_glass"
            yield "fill 23 60 -13 48 67 10 bricks"
        if scene == "covered":
            yield "fill -48 64 -17 48 71 -16 stone_bricks"


def schematic():
    # A v6 schematic with three palette entries, packed in Y,Z,X order.
    size = 96, 24, 80
    volume = size[0] * size[1] * size[2]
    words = [0] * (volume // 32)
    count = 0
    for y in range(size[1]):
        for z in range(size[2]):
            for x in range(size[0]):
                slab = y % 6 == 0 and (x // 16 + z // 16 + y // 6) % 3 != 1
                pier = x % 8 < 2 and z % 8 < 2
                wall = (x % 16 == 0 or z % 16 == 0) and (x + z) % 8 < 5
                if slab or pier or wall:
                    index = (y * size[2] + z) * size[0] + x
                    words[index // 32] |= (1 if pier else 2) << (2 * (index % 32))
                    count += 1
    assert count == 38400

    def string(text):
        data = text.encode("ascii")
        return struct.pack(">H", len(data)) + data

    def tag(kind, name, data):
        return bytes([kind]) + string(name) + data

    def integer(name, val):
        return tag(3, name, struct.pack(">i", val))

    def vec(name, coords):
        return tag(10, name, b"".join(integer(k, v) for k, v in zip("xyz", coords)) + b"\0")

    palette = ("air", "stone_bricks", "quartz_block")
    states = b"".join(tag(8, "Name", string("minecraft:" + block)) + b"\0" for block in palette)
    region = (vec("Position", (0, 0, 0)) + vec("Size", size)
              + tag(9, "BlockStatePalette", struct.pack(">Bi", 10, len(palette)) + states)
              + tag(12, "BlockStates", struct.pack(">i", len(words)) + struct.pack(f">{len(words)}Q", *words))
              + b"".join(tag(9, name, struct.pack(">Bi", 10, 0)) for name in
                         ("Entities", "TileEntities", "PendingBlockTicks", "PendingFluidTicks")) + b"\0")
    metadata = (tag(8, "Name", string("Gallery")) + tag(8, "Author", string("Renderer"))
                + integer("TotalVolume", volume) + integer("TotalBlocks", count)
                + integer("RegionCount", 1) + vec("EnclosingSize", size) + b"\0")
    root = (integer("Version", 6) + integer("SubVersion", 1) + integer("MinecraftDataVersion", 5141)
            + tag(10, "Metadata", metadata) + tag(10, "Regions", tag(10, "Gallery", region) + b"\0") + b"\0")
    return gzip.compress(tag(10, "", root), mtime=0)


def pack(dst):
    meta = {"pack": {"description": "Renderer scenes", "min_format": [129, 0], "max_format": [129, 0]}}
    with zipfile.ZipFile(dst, "x") as out:
        out.writestr(zipfile.ZipInfo("pack.mcmeta"), json.dumps(meta))
        for name in ("water", "open", "covered", "warehouse", "shulkers", "projection"):
            # The user runs this in chat. Do not change other players' modes or positions.
            lines = commands(name)
            entry = zipfile.ZipInfo(f"data/renderer/function/{name}.mcfunction")
            out.writestr(entry, "\n".join(lines) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    pack(args.output / "renderer.zip")
    (args.output / "Gallery.litematic").write_bytes(schematic())
