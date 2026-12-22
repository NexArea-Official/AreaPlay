"""Fichiers de la bulle "Area Play Launcher" (relais des ISO PSP), livres dans le VPK (dossier launcher/) :
Area Play y ajoute l'eboot.bin d'une bulle Adrenaline Bubble Manager deja installee sur la console (rien d'ABM
n'est livre), puis l'installe avec l'installateur du systeme.

  sce_sys/icon0.png                        icone (publication/graphisme/launcher-icon0_M.png)
  sce_sys/livearea/contents/bg0.png        fond (celui de l'Updater)
  sce_sys/livearea/contents/startup.png    "AREA PLAY / LAUNCHER" avec une petite manette
  sce_sys/livearea/contents/template.xml
  sce_sys/package/head.bin                 en-tete de paquet (modele MIT de VitaDeploy : updater/head_template.bin)

Utilisation : python launcher/generer_launcher.py   (a refaire seulement si une image ou le Title ID change)
"""
import hashlib
import os
import shutil
import struct
import sys

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, 'publication', 'graphisme'))
from icone_updater import C1, FONT, S  # noqa: E402
from icone_launcher import manette  # noqa: E402

TITLE_ID = 'ARPL00003'
CONTENT_ID = f'EP9000-{TITLE_ID}_00-0000000000000000'
OUT = os.path.join(HERE, 'sce_sys')


def digest(data):
    d = hashlib.sha1(data).digest()
    block = bytearray(64)
    block[0:8] = d[4:12]
    block[8:16] = d[4:12]
    block[16:20] = d[12:16]
    block[20] = d[16]
    block[21:24] = d[1:4]
    block[24:32] = block[16:24]
    return hashlib.sha1(bytes(block)).digest()[:16]


def be32(b, off):
    return struct.unpack('>I', b[off:off + 4])[0]


def head_bin():
    head = bytearray(open(os.path.join(ROOT, 'updater', 'head_template.bin'), 'rb').read())
    head[0x30:0x30 + 48] = CONTENT_ID.encode().ljust(48, b'\0')[:48]
    n = be32(head, 0xD0)
    head[n:n + 16] = digest(bytes(head[:n]))
    off, ln, out = be32(head, 0x08), be32(head, 0x10), be32(head, 0xD4)
    head[out:out + 16] = digest(bytes(head[off:off + ln - 64]))
    n = be32(head, 0xE8)
    head[n:n + 16] = digest(bytes(head[:n]))
    return bytes(head)


def startup():
    """Image de lancement d'Area Play, "LAUNCHER" a la place de "VITA EDITION", petite manette au-dessus."""
    base = Image.open(os.path.join(ROOT, 'sce_sys', 'livearea', 'contents', 'startup.png')).convert('RGB')
    px = base.load()
    y0, y1 = 56, 71
    for x in range(95, 252):
        ca, cb = px[x, y0 - 1], px[x, y1]
        for y in range(y0, y1):
            u = (y - y0 + 1) / (y1 - y0 + 1)
            px[x, y] = tuple(int(ca[k] + (cb[k] - ca[k]) * u) for k in range(3))
    W, H = base.size
    lay = Image.new('RGBA', (W * S, H * S), (0, 0, 0, 0))
    dl = ImageDraw.Draw(lay)
    manette(dl, 88 * S, 19 * S, 0.86 * S)
    f = ImageFont.truetype(FONT, int(12.6 * S))
    top = dl.textbbox((0, 0), 'L', font=f)[1]
    x = 101 * S
    for ch in 'LAUNCHER':
        dl.text((x, 59 * S - top), ch, font=f, fill=C1, stroke_width=int(0.55 * S), stroke_fill=C1)
        x += dl.textlength(ch, font=f) + 2.4 * S
    base = base.convert('RGBA')
    base.alpha_composite(lay.resize((W, H), Image.LANCZOS))
    return base.convert('RGB')


def main():
    la = os.path.join(OUT, 'livearea', 'contents')
    os.makedirs(la, exist_ok=True)
    os.makedirs(os.path.join(OUT, 'package'), exist_ok=True)
    shutil.copy(os.path.join(ROOT, 'publication', 'graphisme', 'launcher-icon0_M.png'), os.path.join(OUT, 'icon0.png'))
    for f in ('bg0.png', 'template.xml'):
        shutil.copy(os.path.join(ROOT, 'updater', 'sce_sys', 'livearea', 'contents', f), os.path.join(la, f))
    startup().quantize(256).save(os.path.join(la, 'startup.png'), optimize=True)
    open(os.path.join(OUT, 'package', 'head.bin'), 'wb').write(head_bin())
    print('ok', CONTENT_ID)


if __name__ == '__main__':
    main()
