"""Skyfield RC logo - a falcon's head in three strokes - and everything made from it:
  Docs/Brand/          skyfield_logo.svg (page text colour), _black / _white SVG + PNG, skyfield_banner.png
  SkyfieldFalcon.ico   Windows shortcut icon
  Content/PhoneController/icon-192.png, icon-512.png   phone controller (home screen)
  Content/UI/skyfield_logo.svg   the simulator's title screen
Needs Microsoft Edge (renders the SVG) and Pillow.  usage: python Docs/Brand/make_brand.py"""
import os, subprocess, tempfile, time
from concurrent.futures import ThreadPoolExecutor
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
EDGE = r'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe'
BLUE = '#1257e0'
# 512 x 512 around the origin; the mark itself is about 450 x 320
HEAD = ('M-230 44 C-176 -96 -56 -172 62 -164 C142 -158 198 -112 218 -22 C223 0 221 22 212 46 C204 10 186 -18 156 -34 C132 -47 104 -51 70 -50 C-30 -46 -130 -14 -230 44Z '
        'M56 -118 L136 -86 C106 -74 74 -84 56 -118Z '
        'M-206 102 C-118 16 -14 -22 94 -24 C76 18 30 40 -20 52 C-86 67 -146 74 -206 102Z '
        'M-160 156 C-106 108 -42 92 38 77 C10 126 -64 157 -160 156Z')


def mark(scale): return '<path fill-rule="evenodd" transform="scale(%g) translate(5 4)" d="%s"/>' % (scale, HEAD)


def svg(body, view='-256 -256 512 512', fill='currentColor'):
    return '<svg xmlns="http://www.w3.org/2000/svg" viewBox="%s"><g fill="%s">%s</g></svg>\n' % (view, fill, body)


def render(job):
    out, s, w, h = job
    tmp, t0 = tempfile.mkdtemp(), time.time() - 1
    page = os.path.join(tmp, 'p.html')
    with open(page, 'w', encoding='utf-8') as f:
        f.write('<meta charset="utf-8"><body style="margin:0;background:transparent;overflow:hidden">' + s.replace('<svg ', '<svg style="display:block;width:%dpx;height:%dpx" ' % (w, h), 1))
    subprocess.run([EDGE, '--headless=new', '--disable-gpu', '--hide-scrollbars', '--default-background-color=00000000', '--user-data-dir=' + os.path.join(tmp, 'u'),
                    '--window-size=%d,%d' % (w, h), '--screenshot=' + out, 'file:///' + page.replace('\\', '/')], capture_output=True, timeout=50)
    last = -1  # Edge can return before the image is written
    for _ in range(60):
        size = os.path.getsize(out) if os.path.exists(out) and os.path.getmtime(out) >= t0 else 0
        if size and size == last: return
        last = size
        time.sleep(.25)
    raise RuntimeError('no image: ' + out)


def main():
    P = lambda *p: os.path.join(ROOT, *p)
    tmp = tempfile.mkdtemp()
    black, white = svg(mark(1.06), fill='#000000'), svg(mark(1.06), fill='#ffffff')
    for name, s in (('skyfield_logo', svg(mark(1.06))), ('skyfield_logo_black', black), ('skyfield_logo_white', white)):
        with open(os.path.join(HERE, name + '.svg'), 'w', encoding='utf-8') as f: f.write(s)
    os.makedirs(P('Content', 'UI'), exist_ok=True)
    with open(P('Content', 'UI', 'skyfield_logo.svg'), 'w', encoding='utf-8') as f: f.write(white)
    square = lambda r: '<rect x="-256" y="-256" width="512" height="512" rx="%d" fill="%s"/>' % (r, BLUE)
    text = ('<g font-family="Bahnschrift, DIN Alternate, Segoe UI, sans-serif" transform="translate(565 284) skewX(-10)"><text font-size="160" font-weight="700" letter-spacing="5">SKYFIELD'
            '<tspan font-weight="300" dx="34">RC</tspan></text></g>')
    banner = svg('<rect width="1640" height="460" fill="%s"/><g transform="translate(290 234) scale(.88)">%s</g>%s' % (BLUE, mark(1), text), '0 0 1640 460', '#ffffff')
    jobs = [(os.path.join(HERE, 'skyfield_logo_black.png'), black, 1024, 1024), (os.path.join(HERE, 'skyfield_logo_white.png'), white, 1024, 1024),
            (os.path.join(HERE, 'skyfield_banner.png'), banner, 1640, 460),
            (os.path.join(tmp, 'win.png'), svg(square(96) + mark(1.0), fill='#ffffff'), 1024, 1024),
            (os.path.join(tmp, 'phone.png'), svg(square(0) + mark(.74), fill='#ffffff'), 1024, 1024)]  # inside the round mask Android may use
    with ThreadPoolExecutor(5) as ex: list(ex.map(render, jobs))
    Image.open(os.path.join(tmp, 'win.png')).convert('RGBA').save(P('SkyfieldFalcon.ico'), sizes=[(k, k) for k in (16, 24, 32, 48, 64, 128, 256)])
    phone = Image.open(os.path.join(tmp, 'phone.png')).convert('RGB')
    for n in (192, 512): phone.resize((n, n), Image.LANCZOS).save(P('Content', 'PhoneController', 'icon-%d.png' % n))


if __name__ == '__main__': main()
