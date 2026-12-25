"""Tells the Pedal Box plugin about the guitar while it is played: a small piece of memory that both open by name. src/live.h reads the same layout."""
import ctypes, mmap, os, threading

NOTHING, PLAYING, SWEEPING = range(3)                                      # no tones; the guitar can be played and its knobs are followed; loud tones all over, so the plugin falls silent
NUMBERS = ('henry', 'ohms', 'farads', 'pots', 'loss', 'iron', 'edge', 'heardOhms', 'heardFarads', 'volume', 'tone')
class Block(ctypes.Structure): _fields_ = [(k, ctypes.c_uint32) for k in ('version', 'turn', 'beat', 'mode', 'serial', 'spare')]+[(k, ctypes.c_double) for k in NUMBERS]
VERSION = 0x31474250

class Link:
    """The plugin counts on two things: turn is odd while the numbers change, and beat goes on at least once a second. A program that dies says no goodbye, but its beat stops."""
    def __init__(self, name=None):
        self.memory = mmap.mmap(-1, 4096, tagname=name or os.environ.get('PEDALBOX_LINK') or 'Local\\PedalBoxGuitar'); self.block = Block.from_buffer(self.memory)
        self.tell(NOTHING); self.block.version = VERSION; self.over = threading.Event(); self.heart = threading.Thread(target=self.live, daemon=True); self.heart.start()
    def live(self):                                                        # beside the window, which stands still while somebody drags it
        while not self.over.wait(.1): self.block.beat += 1
    def tell(self, mode, **numbers):
        """numbers: any of NUMBERS; the others stay as they are. A guitar that differs from the last one gets a serial number of its own: the plugin then builds its circuits anew."""
        b = self.block; b.turn |= 1; b.mode = mode; fresh = False
        for k, v in numbers.items(): fresh |= k not in ('volume', 'tone') and getattr(b, k) != v; setattr(b, k, v)
        if fresh: b.serial = b.serial % 0xffffffff+1
        b.turn += 1
    def close(self): self.tell(NOTHING); self.block.beat += 1; self.over.set(); self.heart.join()
