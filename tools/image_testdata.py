# Generates the image decoder test data in tests/data/images (run from the repository root):
#   python tools/image_testdata.py
# JPEG files written by Pillow (libjpeg-turbo) in every mode the decoder supports, and what
# libjpeg-turbo decodes them to (RGB, as PNG) at full size and with DCT scaling (Pillow's draft
# mode: 1/2, 1/4, 1/8), which tests/test_images.cpp compares against.
import io
import math
import os
import struct

from PIL import Image, ImageOps

OUT = os.path.join("tests", "data", "images")


def pattern(w, h, seed=1):
    """Smooth gradients, hard edges, a checker band and fine noise: every frequency range."""
    img = Image.new("RGB", (w, h))
    px = img.load()
    state = seed
    for y in range(h):
        for x in range(w):
            state = (state * 1103515245 + 12345) & 0x7FFFFFFF
            noise = (state >> 16) % 24 - 12
            r = int(255 * x / max(1, w - 1))
            g = int(255 * y / max(1, h - 1))
            b = int(128 + 120 * math.sin(x * 0.35) * math.cos(y * 0.21))
            if (x // 6 + y // 6) % 2 == 0 and h // 3 < y < h // 2:
                r, g, b = 250, 250, 245
            if x > w * 2 // 3 and y > h * 2 // 3:
                r, g, b = 20, 40 + noise * 2, 200
            px[x, y] = (
                max(0, min(255, r + noise)),
                max(0, min(255, g + noise)),
                max(0, min(255, b + noise)),
            )
    return img


def save(name, data):
    with open(os.path.join(OUT, name), "wb") as f:
        f.write(data)


def jpeg_bytes(img, **opts):
    buf = io.BytesIO()
    img.save(buf, "JPEG", **opts)
    return buf.getvalue()


def progressive_examples():
    """Small, valid files with explicit scan/table choices not exposed by Pillow's encoder."""
    def segment(marker, body):
        return bytes([255, marker]) + struct.pack(">H", len(body) + 2) + body

    def quant(value):
        return segment(0xdb, bytes([0]) + bytes([value]) * 64)

    def frame(side, ids):
        return segment(0xc2, struct.pack(">BHHB", 8, side, side, len(ids))
                       + b"".join(bytes([i, 0x11, 0]) for i in ids))

    def huff(slot, symbols):
        counts = bytes([1] * len(symbols)) + bytes(16 - len(symbols))
        return segment(0xc4, bytes([slot]) + counts + bytes(symbols))

    def scan(component, k, bits):
        data = int(bits + "1" * (-len(bits) % 8), 2).to_bytes((len(bits) + 7) // 8, "big")
        return segment(0xda, bytes([1, component, 0, k, k, 0])) + data.replace(b"\xff", b"\xff\x00")

    soi, eoi = b"\xff\xd8", b"\xff\xd9"
    # Each RGB component has DC=8. Slot zero is redefined at each component's first scan.
    tables = soi + frame(8, b"RGB") + huff(0, [4])
    for component, scale in zip(b"RGB", (8, 16, 32)):
        tables += quant(scale) + scan(component, 0, "01000")
    save("scan_quant.jpg", tables + eoi)
    # 4096 blocks and 64 legal spectral partitions. Only the last AC scan contributes detail.
    spectral = soi + frame(512, [1]) + quant(64) + huff(0, [0]) + huff(16, [0, 1])
    for k in range(64):
        spectral += scan(1, k, ("101" if k == 63 else "0") * 4096)
    save("scan_spectral.jpg", spectral + eoi)
    save("panorama.jpg", jpeg_bytes(Image.new("L", (32768, 256), 85), optimize=True))


def png_bytes(img):
    buf = io.BytesIO()
    img.save(buf, "PNG", optimize=True)
    return buf.getvalue()


def reference(data, scale):
    im = Image.open(io.BytesIO(data))
    if scale > 1:
        w, h = im.size
        # Pillow picks the largest scale s with w // s and h // s at least the request.
        im.draft(im.mode, (w // scale, h // scale))
        assert im.size == ((w + scale - 1) // scale, (h + scale - 1) // scale), im.size
    return im.convert("RGB")


def main():
    os.makedirs(OUT, exist_ok=True)
    small = pattern(61, 47)
    big = pattern(160, 120, seed=7)
    cases = [
        ("base420", small, dict(quality=90, subsampling="4:2:0")),
        ("base422", small, dict(quality=90, subsampling="4:2:2")),
        ("base444", small, dict(quality=90, subsampling="4:4:4")),
        ("prog420", small, dict(quality=90, subsampling="4:2:0", progressive=True)),
        ("prog444", small, dict(quality=85, subsampling="4:4:4", progressive=True)),
        ("rst420", small, dict(quality=90, subsampling="4:2:0", restart_marker_blocks=3)),
        ("progrst", small, dict(quality=80, subsampling="4:2:0", progressive=True, restart_marker_rows=1)),
        ("gray", small.convert("L"), dict(quality=90)),
        ("cmyk", small.convert("CMYK"), dict(quality=95)),
        ("opt420", big, dict(quality=75, subsampling="4:2:0", optimize=True)),
        ("prog_big", big, dict(quality=75, subsampling="4:2:0", progressive=True)),
        ("base_big444", big, dict(quality=92, subsampling="4:4:4")),
    ]
    for name, img, opts in cases:
        data = jpeg_bytes(img, **opts)
        save(name + ".jpg", data)
        scales = (1, 2, 4, 8) if img.size[0] >= 100 or name in ("base420", "prog420") else (1,)
        for s in scales:
            save("%s_%d.png" % (name, s), png_bytes(reference(data, s)))
    # A four-plane JPEG tagged as Adobe YCCK instead of CMYK. libjpeg interprets the first
    # three planes as luminance and chroma; save its independent RGB conversion.
    data = bytearray(jpeg_bytes(small.convert("CMYK"), quality=95))
    data[data.index(b"Adobe") + 11] = 2
    save("ycck.jpg", data)
    save("ycck_1.png", png_bytes(reference(data, 1)))
    # EXIF orientation 6 (turn 90 degrees clockwise to show): the reference is the upright image.
    exif = Image.Exif()
    exif[0x0112] = 6
    data = jpeg_bytes(small, quality=90, subsampling="4:4:4", exif=exif.tobytes())
    save("orient6.jpg", data)
    save("orient6_1.png", png_bytes(ImageOps.exif_transpose(Image.open(io.BytesIO(data))).convert("RGB")))
    # A straight-alpha RGBA PNG for the box filter and premultiplication.
    rgba = pattern(37, 23, seed=3).convert("RGBA")
    a = rgba.load()
    for y in range(23):
        for x in range(37):
            r, g, b, _ = a[x, y]
            a[x, y] = (r, g, b, (x * 7 + y * 11) % 256)
    save("rgba.png", png_bytes(rgba))
    progressive_examples()
    # The arrays tests/test_images.cpp embeds.
    with open(os.path.join("tests", "images_embed.inc"), "w", newline="\n") as f:
        f.write("// Generated from tests/data/images (tools/image_testdata.py): one array per file.\n")
        for name in sorted(os.listdir(OUT)):
            f.write('const u8 kImg_%s[] = {\n#embed "data/images/%s"\n};\n' % (name.replace(".", "_"), name))
    for f in sorted(os.listdir(OUT)):
        print("%6d %s" % (os.path.getsize(os.path.join(OUT, f)), f))


if __name__ == "__main__":
    main()
