"""Draws levers.png, the frames and upright names of the DIP switches: the face maker has no turned text. Usage: python levers.py <FaceplateMaker/fonts>"""
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

S, W, H, TOP = 40, 84, 26, 3.2                                              # dots per mm, size in mm, y of the upper edge; faceplate.json places it at y = TOP-H/2
INK = (58, 27, 12); font = lambda cap, f: ImageFont.truetype(str(Path(sys.argv[1])/f'{f}.ttf'), round(cap*S/.7))
im = Image.new('RGBA', (W*S, H*S), INK+(0,)); d = ImageDraw.Draw(im); X, Y = lambda x: (x+W/2)*S, lambda y: (TOP-y)*S
small, large = font(1.55, 'BarlowSemiCondensed-SemiBold'), font(1.9, 'Barlow-Bold')
for x, group, names in ((-30.5, 'TONE', 'LOW C,LOW R,DEPTH,HIGH C,HIGH R'), (-10.17, 'CLIP 2', 'GAIN,RANGE,COMP,DEPTH,INPUT'), (10.17, 'CLIP 1', 'GAIN,RANGE,COMP,DEPTH,INPUT'), (30.5, 'INPUT', 'GAIN,RANGE,COMP,DEPTH,INPUT')):
    d.rounded_rectangle((X(x-8.6), Y(2.2), X(x+8.6), Y(-20.8)), 1.8*S, fill=(255, 244, 220, 70), outline=INK+(255,), width=round(.35*S))
    d.text((X(x), Y(.1)), group, INK+(255,), large, 'mm')
    for k, name in enumerate(names.split(',')):                             # read from below, the end of the name at the lever
        t = Image.new('RGBA', (8*S, round(2.4*S)), INK+(0,)); ImageDraw.Draw(t).text((8*S, 1.2*S), name, INK+(255,), small, 'rm'); t = t.rotate(90, expand=True)
        im.alpha_composite(t, (round(X(x+2.54*(k-2)))-t.width//2, round(Y(-12.5))))
im.save(Path(__file__).with_name('levers.png'), optimize=True)
