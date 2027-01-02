#!/usr/bin/env python3
"""Makes the game's data ready for the original Xbox: `make assets` runs it over the folder of pk3 files.

The data as it ships is made for PCs: JPEG and TGA pictures up to 1024 x 1024 in deflated zip archives. On the
console each picture had to be decoded (4 MB in one block for a 1024 x 1024 one), scaled and compressed to DXT at
every map load: half a minute of loading, and maps whose pictures did not fit the 64 MB while they were decoded.
Here that work is done once, on the PC:

- every picture becomes a DDS file of DXT blocks with all its mipmap levels (XODK's texture_compressor: DXT1, DXT1
  with one-bit alpha or DXT5 by the picture's alpha), at the same path with the extension .dds. Sides that are not
  powers of two are scaled up to the next one, as the engine did at load. The console reads the levels it wants
  (it skips the largest for r_picmip) and hands the blocks to the GPU as they are;
- every picture under textures/ also gets a normal map, normalmaps/<its path>.dds, at half its size: the picture's
  brightness as a height (smoothed 1 2 1), the slopes to its neighbours as the normal's x and y, the brightness as
  gloss in the alpha, DXT5. The renderer lights the world's surfaces per pixel with them (tr_nv2a.c);
- DDS and Ogg files are stored in the archives, not deflated: they do not shrink, and a seek in a deflated entry
  inflates it again from its start (the music's decoder seeks to the end of its file when it opens it);
- every WAV file becomes Xbox ADPCM (XODK's adpcm_encoder), which the console's sound chip plays as it is: 28% of the
  size in the file and in memory. A sound that the code or a map loops is encoded with --loop, which adds no silence
  at the loop point. Music stays as it is: the software mixer streams it;
- a player model's icon pictures stay beside their DDS files, because the game's code looks for them by name;
- everything else is copied as it is.

usage: make_assets.py --compressor PATH/texture_compressor --adpcm PATH/adpcm_encoder [--jobs N] IN_FOLDER OUT_FOLDER
"""

import argparse
import multiprocessing
import os
import re
import struct
import subprocess
import sys
import tempfile
import zipfile

from PIL import Image, ImageChops, ImageFilter, ImageMath

PICTURE_EXTENSIONS = (".tga", ".jpg", ".jpeg", ".png", ".bmp", ".pcx")
STORED_EXTENSIONS = (".dds", ".ogg", ".wav", ".md3", ".skin", ".shader", ".bsp", ".aas")
SOUND_RATE = 22050  # the console mixes at 22 kHz (s_sdlSpeed): sounds at that rate and 16 bits load without resampling
# The relief's strength, as r_bumpStrength was on the console: slopes are in heights (0 to 255) a texel, so a
# larger picture has gentler ones for the same relief.
BUMP_STRENGTH = 6.0
NORMAL_MAP_FOLDER = "normalmaps/"
# The sounds the game's code loops (code/openarena: trap_S_AddLoopingSound's and s.loopSound's); the maps' own are read
# from their entities (looping_sounds).
LOOPING_SOUNDS = {"sound/" + name + ".wav" for name in (
    "items/flight", "player/fry", "weapons/weapon_hover", "weapons/bfg/bfg_hum", "weapons/grapple/grappull",
    "weapons/lightning/lg_hum", "weapons/melee/fsthum", "weapons/melee/fstrun", "weapons/plasma/lasfly",
    "weapons/proxmine/wstbtick", "weapons/railgun/rg_hum", "weapons/rocket/rockfly", "weapons/vulcan/wvulfire")}


def next_power_of_two(value):
    power = 1
    while power < value:
        power <<= 1
    return power


def wrapped(image, margin):
    """image with margin texels of itself around it, as it tiles."""
    width, height = image.size
    tiled = Image.new(image.mode, (width + 2 * margin, height + 2 * margin))
    for y in (-height, 0, height):
        for x in (-width, 0, width):
            tiled.paste(image, (x + margin, y + margin))
    return tiled


def make_normal_map(picture):
    """The normal map of picture (RGBA), at half its size: rgb the direction as 0.5 + 0.5 v, alpha the gloss."""
    width, height = picture.size
    heights = picture.convert("RGB").convert("L")
    margin = 2
    tiled = wrapped(heights, margin)
    smooth = tiled.filter(ImageFilter.Kernel((3, 3), (1, 2, 1, 2, 4, 2, 1, 2, 1), scale=16))
    as_float = smooth.convert("F")
    # Sobel slopes across and down, as floats (the kernel filter wants 8-bit pictures, so shift and subtract)
    right = ImageChops.offset(as_float, -1, 0)
    left = ImageChops.offset(as_float, 1, 0)
    below = ImageChops.offset(as_float, 0, -1)
    above = ImageChops.offset(as_float, 0, 1)

    def column(image):
        return ImageMath.eval("a + 2 * b + c", a=ImageChops.offset(image, 0, 1), b=image, c=ImageChops.offset(image, 0, -1))

    def row(image):
        return ImageMath.eval("a + 2 * b + c", a=ImageChops.offset(image, 1, 0), b=image, c=ImageChops.offset(image, -1, 0))

    strength = BUMP_STRENGTH * (2.0 if width >= 512 else 1.0) / 255.0
    slope_x = ImageMath.eval("(r - l) * k", r=column(right), l=column(left), k=0.25 * strength)
    slope_y = ImageMath.eval("(b - a) * k", b=row(below), a=row(above), k=0.25 * strength)
    scale = ImageMath.eval("1.0 / ((x * x + y * y + 1.0) ** 0.5)", x=slope_x, y=slope_y)
    red = ImageMath.eval("convert((0.5 - 0.5 * x * s) * 255.0 + 0.5, 'L')", x=slope_x, s=scale)
    green = ImageMath.eval("convert((0.5 - 0.5 * y * s) * 255.0 + 0.5, 'L')", y=slope_y, s=scale)
    blue = ImageMath.eval("convert((0.5 + 0.5 * s) * 255.0 + 0.5, 'L')", s=scale)
    box = (margin, margin, margin + width, margin + height)
    normal = Image.merge("RGBA", (red.crop(box), green.crop(box), blue.crop(box), smooth.crop(box)))
    return normal.resize((max(width // 2, 4), max(height // 2, 4)), Image.BOX)


def compress(compressor, picture, options, folder, name):
    """picture as DDS bytes."""
    source = os.path.join(folder, name + ".png")
    target = os.path.join(folder, name + ".dds")
    picture.save(source)
    subprocess.run([compressor] + options + [source, target], check=True, stdout=subprocess.DEVNULL)
    with open(target, "rb") as file:
        data = file.read()
    os.remove(source)
    os.remove(target)
    return data


def convert_picture(job):
    """(path in the archive, the picture's bytes) -> [(path, DDS bytes), ...], or None when it cannot be read."""
    compressor, path, data = job
    try:
        with tempfile.TemporaryDirectory() as folder:
            original = os.path.join(folder, "original" + os.path.splitext(path)[1].lower())
            with open(original, "wb") as file:
                file.write(data)
            picture = Image.open(original).convert("RGBA")
            width, height = picture.size
            size = (next_power_of_two(width), next_power_of_two(height))
            if size != picture.size:
                picture = picture.resize(size, Image.LANCZOS)
            base = os.path.splitext(path)[0]
            results = [(base + ".dds", compress(compressor, picture, [], folder, "picture"))]
            if path.lower().startswith("textures/") and min(size) >= 16:
                normal = make_normal_map(picture)
                results.append((NORMAL_MAP_FOLDER + base + ".dds", compress(compressor, normal, ["--format", "dxt5"], folder, "normal")))
            return path, results
    except Exception as error:  # a picture PIL cannot read stays as it is; the console decodes it as before
        return path, "%s: %s" % (type(error).__name__, error)


def convert_sound(data):
    """A WAV file as 16-bit PCM at SOUND_RATE, channels as they are: the console then loads it with a plain read (it
    is stored, not deflated) and copies it into sound memory without resampling. None when it is not plain PCM or
    already so."""
    import audioop
    import io
    import wave
    try:
        with wave.open(io.BytesIO(data)) as source:
            channels, width, rate = source.getnchannels(), source.getsampwidth(), source.getframerate()
            frames = source.readframes(source.getnframes())
    except Exception:
        return None
    if width == 2 and rate == SOUND_RATE:
        return None
    if width == 1:
        frames = audioop.lin2lin(audioop.bias(frames, 1, -128), 1, 2)
    elif width != 2:
        frames = audioop.lin2lin(frames, width, 2)
    if rate != SOUND_RATE:
        frames, _ = audioop.ratecv(frames, 2, channels, rate, SOUND_RATE, None)
    output = io.BytesIO()
    with wave.open(output, "wb") as target:
        target.setnchannels(channels)
        target.setsampwidth(2)
        target.setframerate(SOUND_RATE)
        target.writeframes(frames)
    return output.getvalue()


def looping_sounds(folder, archives):
    """LOOPING_SOUNDS and the sounds the maps loop: a target_speaker's with LOOPED_ON or LOOPED_OFF, a mover's noise."""
    names = set(LOOPING_SOUNDS)
    for name in archives:
        with zipfile.ZipFile(os.path.join(folder, name)) as archive:
            for entry in archive.infolist():
                if not entry.filename.lower().endswith(".bsp"):
                    continue
                data = archive.read(entry)
                offset, length = struct.unpack_from("<II", data, 8)
                for entity in re.findall(r"\{[^}]*\}", data[offset:offset + length].decode("latin-1")):
                    keys = {key.lower(): value for key, value in re.findall(r'"([^"]*)"\s+"([^"]*)"', entity)}
                    speaker = keys.get("classname", "").lower() == "target_speaker"
                    if "noise" not in keys or (speaker and not int(keys.get("spawnflags") or 0) & 3):
                        continue
                    sound = keys["noise"].lower().replace("\\", "/").lstrip("/")
                    names.add(sound if sound.endswith(".wav") else sound + ".wav")
    return names


def encode_sound(job):
    """(path in the archive, the WAV file's bytes) -> (path, bytes, whether encoded): Xbox ADPCM, or 16-bit PCM for
    music and for what the encoder refuses."""
    encoder, path, data, looping = job
    data = convert_sound(data) or data
    if not path.lower().startswith("sound/"):
        return path, data, False
    with tempfile.TemporaryDirectory() as folder:
        source, target = os.path.join(folder, "in.wav"), os.path.join(folder, "out.wav")
        with open(source, "wb") as file:
            file.write(data)
        result = subprocess.run([encoder] + (["--loop"] if looping else []) + [source, target], stdout=subprocess.DEVNULL,
                                stderr=subprocess.PIPE, text=True)
        if result.returncode != 0:
            print("  kept %s (%s)" % (path, result.stderr.strip()))
            return path, data, False
        with open(target, "rb") as file:
            return path, file.read(), True


def is_looked_for_by_name(path):
    """Whether the game's code asks for the picture file itself: it lists a player model's icon_*.tga files to find
    the model's skins, and takes a model for missing without its icon. Those stay beside their DDS files (they are
    small); the renderer still draws from the DDS."""
    lower = path.lower()
    return lower.startswith("models/players/") and os.path.basename(lower).startswith("icon_")


def convert_archive(compressor, encoder, looping, source, target, pool):
    with zipfile.ZipFile(source) as archive:
        entries = archive.infolist()
        pictures = [entry for entry in entries if entry.filename.lower().endswith(PICTURE_EXTENSIONS) and entry.file_size > 0]
        converted = dict(pool.imap_unordered(convert_picture, ((compressor, entry.filename, archive.read(entry)) for entry in pictures),
                                             chunksize=8))
        sounds = {path: (data, encoded) for path, data, encoded in pool.imap_unordered(encode_sound, (
            (encoder, entry.filename, archive.read(entry), entry.filename.lower() in looping)
            for entry in entries if entry.filename.lower().endswith(".wav") and entry.file_size > 0), chunksize=8)}
        kept = 0
        written = set()
        with zipfile.ZipFile(target, "w") as output:
            for entry in entries:
                result = converted.get(entry.filename)
                if isinstance(result, list):
                    for path, data in result:
                        if path.lower() not in written:
                            written.add(path.lower())
                            output.writestr(zipfile.ZipInfo(path, entry.date_time), data, zipfile.ZIP_STORED)
                    if not is_looked_for_by_name(entry.filename):
                        continue
                if isinstance(result, str):
                    print("  kept %s (%s)" % (entry.filename, result))
                    kept += 1
                stored = entry.filename.lower().endswith(STORED_EXTENSIONS) or entry.is_dir()
                information = zipfile.ZipInfo(entry.filename, entry.date_time)
                information.external_attr = entry.external_attr
                data = archive.read(entry)
                if entry.filename in sounds:
                    data = sounds[entry.filename][0]
                output.writestr(information, data, zipfile.ZIP_STORED if stored else zipfile.ZIP_DEFLATED)
    return len(pictures) - kept, kept, sum(encoded for _, encoded in sounds.values())


NUMBER_NAMES = ["zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "minus"]
NUMBER_ATLAS = "gfx/2d/numbers/atlas_xodk"
NUMBER_CELL = 64
NUMBER_COLUMNS = 8
HUD_ARCHIVE = "pak9-xodk-hud.pk3"


def dds_level0(data):
    """(width, height, four CC, the first level's blocks) of a DDS file of DXT blocks."""
    import struct
    height, width = struct.unpack("<II", data[12:20])
    four_cc = data[84:88]
    block = 8 if four_cc == b"DXT1" else 16
    return width, height, four_cc, data[128:128 + ((width + 3) // 4) * ((height + 3) // 4) * block]


def make_number_atlas(compressor, output):
    """The status bar's digits (gfx/2d/numbers/*_32b) in one DXT5 texture, NUMBER_COLUMNS of them a row, with a shader
    of the digits' own: the game draws a number from it as one picture a digit of the one shader, which the renderer
    batches into one draw, where each digit was a draw of its own texture (code/openarena/code/cgame/cg_draw.c
    CG_DrawField). The digits' DXT5 blocks are copied as they are; one stored as DXT1 is made DXT5 by the compressor.
    Written to HUD_ARCHIVE beside the converted archives, the last of them, so nothing overrides it."""
    import io
    import struct
    found = {}
    for name in sorted(os.listdir(output)):
        if not name.lower().endswith(".pk3") or name == HUD_ARCHIVE:
            continue
        with zipfile.ZipFile(os.path.join(output, name)) as archive:
            for number in NUMBER_NAMES:
                path = "gfx/2d/numbers/%s_32b.dds" % number
                if path in archive.namelist():
                    found[number] = archive.read(path)   # (later archives win, as on the console)
    if len(found) != len(NUMBER_NAMES):
        print("  no number atlas: %d of %d digits found" % (len(found), len(NUMBER_NAMES)))
        return
    rows = (len(NUMBER_NAMES) + NUMBER_COLUMNS - 1) // NUMBER_COLUMNS
    width, height = NUMBER_CELL * NUMBER_COLUMNS, next_power_of_two(NUMBER_CELL * rows)
    across = width // 4
    blocks = bytearray(across * (height // 4) * 16)
    for index, number in enumerate(NUMBER_NAMES):
        data = found[number]
        cell_width, cell_height, four_cc, level = dds_level0(data)
        if (cell_width, cell_height) != (NUMBER_CELL, NUMBER_CELL):
            print("  no number atlas: %s is %d x %d" % (number, cell_width, cell_height))
            return
        if four_cc != b"DXT5":
            with tempfile.TemporaryDirectory() as folder:
                picture = Image.open(io.BytesIO(data)).convert("RGBA")
                cell_width, cell_height, four_cc, level = dds_level0(compress(compressor, picture, ["--format", "dxt5"], folder, "digit"))
        cell_across = NUMBER_CELL // 4
        x0, y0 = (index % NUMBER_COLUMNS) * cell_across, (index // NUMBER_COLUMNS) * cell_across
        for y in range(cell_across):
            row = level[y * cell_across * 16:(y + 1) * cell_across * 16]
            start = ((y0 + y) * across + x0) * 16
            blocks[start:start + len(row)] = row
    header = bytearray(found["zero"][:128])
    struct.pack_into("<IIIII", header, 8, 0x81007, height, width, len(blocks), 0)   # flags: no mipmap count
    struct.pack_into("<I", header, 28, 1)                                           # one level
    struct.pack_into("<I", header, 108, 0x1000)                                     # caps: a texture
    shader = ("// the status bar's digits in one texture (misc/xodk/make_assets.py make_number_atlas)\n"
              "%s\n{\n\tnopicmip\n\tnomipmaps\n\t{\n\t\tmap %s.tga\n\t\tblendFunc GL_SRC_ALPHA GL_ONE_MINUS_SRC_ALPHA\n"
              "\t\trgbgen vertex\n\t}\n}\n" % (NUMBER_ATLAS, NUMBER_ATLAS))
    with zipfile.ZipFile(os.path.join(output, HUD_ARCHIVE), "w") as archive:
        archive.writestr(NUMBER_ATLAS + ".dds", bytes(header) + bytes(blocks), zipfile.ZIP_STORED)
        archive.writestr("scripts/xodk_hud.shader", shader, zipfile.ZIP_STORED)
    print("%s: the status bar's digits as one %d x %d texture" % (HUD_ARCHIVE, width, height))


LOGO_SOURCE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "art", "xquake-logo.png")
LOGO = "gfx/xquake/logo.dds"


def make_logo(compressor, output):
    """The game's logo (art/xquake-logo.png, 512 x 512 with alpha) at 256 x 256, as large as the menus draw it at 720p,
    as DXT5 with its mipmap levels (87 KB), added to the HUD archive for the console's menus (xui_look.cpp)."""
    from PIL import Image
    picture = Image.open(LOGO_SOURCE).convert("RGBA").resize((256, 256), Image.LANCZOS)
    with tempfile.TemporaryDirectory() as folder:
        data = compress(compressor, picture, ["--format", "dxt5"], folder, "logo")
    with zipfile.ZipFile(os.path.join(output, HUD_ARCHIVE), "a") as archive:
        archive.writestr(LOGO, data, zipfile.ZIP_STORED)


# The banner capitals (menu/art/font2_prop) with what they lack drawn in from the menus' other font (font1_prop, as
# q3_ui's propMap has them), scaled to the banner's 36 texels: "!" (DIFFICULTY's NIGHTMARE!) and the digits. Placed
# in the picture's empty rows under the capitals; xui_look.cpp's BANNER_EXTRAS lists where.
BANNER_FONT = "gfx/xquake/font_banner.dds"
BANNER_EXTRAS = [("!", (11, 122, 7))] + [(str(d), glyph) for d, glyph in zip(range(10), [
    (22, 64, 17), (41, 64, 12), (58, 64, 17), (78, 64, 18), (98, 64, 19), (120, 64, 18), (141, 64, 18), (204, 64, 16),
    (162, 64, 17), (182, 64, 18)])]


def picture_from_archives(folder, path):
    """The picture at path as the last archive in folder that has it holds it (the game's own order)."""
    found = None
    for name in sorted(n for n in os.listdir(folder) if n.lower().endswith(".pk3")):
        with zipfile.ZipFile(os.path.join(folder, name)) as archive:
            if path in archive.namelist():
                found = archive.read(path)
    if found is None:
        raise SystemExit("no %s in %s" % (path, folder))
    import io
    return Image.open(io.BytesIO(found)).convert("RGBA")


def make_banner_font(compressor, data, output):
    """The banner capitals with "!" and the digits added (BANNER_EXTRAS), as DXT5 with mipmaps, into the HUD archive."""
    banner = picture_from_archives(data, "menu/art/font2_prop.tga")
    text = picture_from_archives(data, "menu/art/font1_prop.tga")
    x, y = 4, 182
    placed = []
    for character, (gx, gy, gw) in BANNER_EXTRAS:
        glyph = text.crop((gx, gy, gx + gw, gy + 27))
        width = max(1, round(gw * 36 / 27))
        glyph = glyph.resize((width, 36), Image.LANCZOS)
        if x + width > 252:
            x, y = 4, y + 38
        banner.alpha_composite(glyph, (x, y))
        placed.append((character, x, y, width))
        x += width + 3
    with tempfile.TemporaryDirectory() as folder:
        data_bytes = compress(compressor, banner, ["--format", "dxt5"], folder, "banner")
    with zipfile.ZipFile(os.path.join(output, HUD_ARCHIVE), "a") as archive:
        archive.writestr(BANNER_FONT, data_bytes, zipfile.ZIP_STORED)
    return placed


# The intro's lettering ("MADE WITH", "XODK", "XBOX OPEN DEVELOPMENT KIT"), cut from the banner capitals and enlarged
# with clean edges, shaded as forged metal (lit from above, a bright rim) so the menus tint it with its heat; and the
# points of its ink the intro's sparks gather on and burst from (xui_effects.cpp). INTRO_LINES: the text, its capitals'
# height in the 1024 x 512 picture, its top, and the gap between its letters.
INTRO = "gfx/xquake/intro.dds"
INTRO_POINTS = "gfx/xquake/intro.pts"
INTRO_LINES = [("MADE WITH", 54, 34, 14), ("XODK", 236, 116, 30), ("XBOX OPEN DEVELOPMENT KIT", 42, 404, 10)]
INTRO_POINT_COUNT = 700


def banner_capitals():
    """xui_look.cpp's BANNER_CAPITALS: (x, y, width) of A to Z in the banner font's picture, 36 texels tall."""
    source = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "code", "xui", "xui_look.cpp")).read()
    table = source[source.index("BANNER_CAPITALS[26] = {"):]
    table = table[:table.index("};")]
    glyphs = re.findall(r"\{(\d+), (\d+), (\d+)\}", table)
    if len(glyphs) != 26:
        raise SystemExit("xui_look.cpp's BANNER_CAPITALS has %d glyphs, not 26" % len(glyphs))
    return [tuple(int(v) for v in glyph) for glyph in glyphs]


def make_intro(compressor, data, output):
    import random
    import struct
    from PIL import ImageChops, ImageFilter
    banner = picture_from_archives(data, "menu/art/font2_prop.tga").getchannel("A")
    capitals = banner_capitals()
    mask = Image.new("L", (1024, 512), 0)
    for text, height, top, gap in INTRO_LINES:
        line = Image.new("L", (1024, 512), 0)
        scale = height / 36
        letters = []
        for character in text:
            if character == " ":
                letters.append(None)
                continue
            gx, gy, gw = capitals[ord(character) - ord("A")]
            letters.append(banner.crop((gx, gy, gx + gw, gy + 36)).resize((max(1, round(gw * scale)), height), Image.BICUBIC))
        space = round(height * 0.42)
        width = sum(space if letter is None else letter.width for letter in letters) + gap * (len(letters) - 1)
        x = (1024 - width) // 2
        for letter in letters:
            if letter is None:
                x += space + gap
                continue
            line.paste(letter, (x, top), letter)
            x += letter.width + gap
        # the enlarged letters' soft edges drawn back to a clean one, the more the larger they are (the small lines'
        # thin strokes would go with the large one's smoothing)
        sigma = height / 110
        if sigma > 0.6:
            line = line.filter(ImageFilter.GaussianBlur(sigma)).point(lambda v: max(0, min(255, round((v - 96) * 4.0))))
        else:
            line = line.point(lambda v: max(0, min(255, round((v - 40) * 1.6))))
        mask = ImageChops.lighter(mask, line)
    # forged metal: lit from above, a bright rim inside the edge, the middle of the letters darker
    inner = mask.filter(ImageFilter.GaussianBlur(5))
    rim = ImageChops.subtract(mask, inner)
    lit = ImageChops.subtract(mask, ImageChops.offset(mask.filter(ImageFilter.GaussianBlur(1.5)), 0, 5))
    shade = Image.new("L", mask.size, 150)
    shade = ImageChops.add(shade, rim.point(lambda v: min(255, v * 2)))
    shade = ImageChops.add(shade, lit.point(lambda v: min(255, round(v * 0.9))))
    picture = Image.merge("RGBA", (shade, shade, shade, mask))
    # the sparks' points: anywhere in the ink
    ink = [(x, y) for y in range(0, 512, 2) for x in range(0, 1024, 2) if mask.getpixel((x, y)) > 200]
    chosen = random.Random(1996).sample(ink, INTRO_POINT_COUNT)
    points = b"".join(struct.pack("<HH", x, y) for x, y in chosen)
    with tempfile.TemporaryDirectory() as folder:
        data_bytes = compress(compressor, picture, ["--format", "dxt5"], folder, "intro")
    with zipfile.ZipFile(os.path.join(output, HUD_ARCHIVE), "a") as archive:
        archive.writestr(INTRO, data_bytes, zipfile.ZIP_STORED)
        archive.writestr(INTRO_POINTS, points, zipfile.ZIP_STORED)
    return picture


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--compressor", required=True, help="XODK's texture_compressor")
    parser.add_argument("--adpcm", required=True, help="XODK's adpcm_encoder")
    parser.add_argument("--jobs", type=int, default=os.cpu_count())
    parser.add_argument("input")
    parser.add_argument("output")
    arguments = parser.parse_args()
    os.makedirs(arguments.output, exist_ok=True)
    archives = sorted(name for name in os.listdir(arguments.input) if name.lower().endswith(".pk3"))
    if not archives:
        sys.exit("%s has no pk3 files" % arguments.input)
    looping = looping_sounds(arguments.input, archives)
    with multiprocessing.Pool(arguments.jobs) as pool:
        for name in archives:
            source = os.path.join(arguments.input, name)
            target = os.path.join(arguments.output, name)
            done, kept, encoded = convert_archive(arguments.compressor, arguments.adpcm, looping, source, target + ".part", pool)
            os.replace(target + ".part", target)
            print("%s: %d pictures as DDS, %d kept as they were, %d sounds as ADPCM, %.1f MB -> %.1f MB" %
                  (name, done, kept, encoded, os.path.getsize(source) / 1e6, os.path.getsize(target) / 1e6))
    make_number_atlas(arguments.compressor, arguments.output)
    make_logo(arguments.compressor, arguments.output)
    make_intro(arguments.compressor, arguments.input, arguments.output)
    make_banner_font(arguments.compressor, arguments.input, arguments.output)


if __name__ == "__main__":
    main()
