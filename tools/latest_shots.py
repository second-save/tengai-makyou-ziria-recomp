"""Copy the newest N XeniOS screenshots into DIR and make one contact sheet.

    thirdparty/.venv/bin/python tools/latest_shots.py N DIR
Writes DIR/NN.png (oldest first) and DIR/sheet.png (two columns, half size)."""
import os, sys
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SHOTS = ROOT / 'thirdparty/XeniOS/build/bin/macOS/Release/Xenia-edge.app/Contents/MacOS/screenshots'
n, out = int(sys.argv[1]), Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
shots = sorted(SHOTS.glob('*/*.png'), key=os.path.getmtime)[-n:]
imgs = []
for i, p in enumerate(shots):
    im = Image.open(p).convert('RGB')
    im.save(out / ('%02d.png' % i))
    imgs.append(im.resize((im.width // 2, im.height // 2)))
w, h = imgs[0].size
sheet = Image.new('RGB', (w * 2, h * ((len(imgs) + 1) // 2)), 'white')
for i, im in enumerate(imgs):
    sheet.paste(im, ((i % 2) * w, (i // 2) * h))
sheet.save(out / 'sheet.png')
print(out / 'sheet.png')
