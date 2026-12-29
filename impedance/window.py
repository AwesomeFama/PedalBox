"""The window of impedance.py: five steps, then the guitar live."""
import time, tkinter as tk
from tkinter import ttk, simpledialog
import numpy as np
import impedance as im, link

BACK, PANEL, TEXT, DIM, LINE, LIVE, BAD, GOOD = '#1b1c1f', '#25272b', '#e8e6e1', '#9a9890', '#5f9bd6', '#e8a33d', '#e06c5a', '#7dbb74'
WHAT = {'open': ('Nothing plugged in', 'Pull the guitar cable out of the GUITAR jack.'),
        'load': ('Known resistor', 'Hold the resistor between tip and sleeve of the GUITAR jack.\nType in what a multimeter says it is, in ohms:'),
        'short': ('Guitar at zero', 'Plug the guitar in and turn its volume to 0.'),
        'full': ('Guitar full up', 'Volume and tone to 10, one pickup on, strings muted.'),
        'turn': ('Turn the volume', 'Start, then turn the volume slowly from 10 to 0 and back.'),
        'extra': ('Add pickup', 'Switch to another pickup or coil split, volume and tone at 10, strings muted.')}
SIM_PICKUPS = {'Bridge HB': (4.4, 8.2e3, .22, 9e5, 30e-12), 'Split': (2.2, 4.1e3, .15, 1.2e6, -20e-12), 'Neck SC': (2.4, 6.2e3, .12, 1e6, -30e-12)}
HERTZ = np.geomspace(20, 20000, 220)

class Window:
    def __init__(self, a):
        self.a, self.meter, self.audio, self.busy, self.done, self.sent_pk = a, None, None, None, set(), None; self.link = None if a.sim and not a.link else link.Link()
        r = self.root = tk.Tk(); r.title('Guitar impedance'); r.configure(bg=BACK); k = r.winfo_fpixels('1i')/96; r.minsize(round(980*k), round(740*k)); r.option_add('*Font', ('Segoe UI', 10)); r.protocol('WM_DELETE_WINDOW', self.close)
        style = ttk.Style(r); style.theme_use('clam'); style.configure('TButton', background='#3a3d43', foreground=TEXT, borderwidth=0, padding=5); style.map('TButton', background=[('disabled', '#2b2d31'), ('active', '#4a4e56')], foreground=[('disabled', '#6b6a66')])
        style.configure('TCombobox', fieldbackground=BACK, background='#3a3d43', foreground=TEXT, arrowcolor=TEXT, insertcolor=TEXT, borderwidth=0, padding=4); style.map('TCombobox', fieldbackground=[('readonly', BACK), ('disabled', '#2b2d31')], foreground=[('disabled', '#6b6a66')], background=[('active', '#4a4e56')])
        r.option_add('*TCombobox*Listbox.background', PANEL); r.option_add('*TCombobox*Listbox.foreground', TEXT); r.option_add('*TCombobox*Listbox.selectBackground', '#3a3d43'); r.option_add('*TCombobox*Listbox.selectForeground', LIVE)
        left = tk.Frame(r, bg=BACK); left.pack(side='left', fill='y', padx=(12, 6), pady=12); right = tk.Frame(r, bg=BACK); right.pack(side='left', fill='both', expand=True, padx=(6, 12), pady=12); self.steps = {}
        for i, k in enumerate(im.STEPS):
            f = tk.Frame(left, bg=PANEL, padx=10, pady=8); f.pack(fill='x', pady=(0, 8)); top = tk.Frame(f, bg=PANEL); top.pack(fill='x')
            tk.Label(top, text=f'{i+1}  {WHAT[k][0]}', bg=PANEL, fg=TEXT, font=('Segoe UI Semibold', 11)).pack(side='left'); b = ttk.Button(top, text='Start', width=7, command=lambda k=k: self.begin(k)); b.pack(side='right')
            tk.Label(f, text=WHAT[k][1], bg=PANEL, fg=DIM, justify='left', anchor='w', wraplength='250p').pack(fill='x')
            if k == 'load': self.ohms = tk.StringVar(value='10000'); tk.Entry(f, textvariable=self.ohms, width=10, bg=BACK, fg=TEXT, insertbackground=TEXT, relief='flat').pack(anchor='w', pady=3)
            s = tk.Label(f, text='', bg=PANEL, fg=DIM, justify='left', anchor='w', wraplength='250p'); s.pack(fill='x'); self.steps[k] = b, s
        pf = tk.Frame(left, bg=PANEL, padx=10, pady=8); pf.pack(fill='x', pady=(0, 8)); pt = tk.Frame(pf, bg=PANEL); pt.pack(fill='x')
        tk.Label(pt, text='Pickups', bg=PANEL, fg=TEXT, font=('Segoe UI Semibold', 11)).pack(side='left')
        self.rm_btn = ttk.Button(pt, text='Remove', width=7, command=self.drop_pickup); self.rm_btn.pack(side='right', padx=(4, 0))
        add_btn = ttk.Button(pt, text='Add', width=6, command=lambda: self.begin('extra')); add_btn.pack(side='right')
        tk.Label(pf, text='Other switch positions or coil splits (6 s each). Double-click to rename.', bg=PANEL, fg=DIM, justify='left', anchor='w', wraplength='250p').pack(fill='x')
        self.pk_list = tk.Frame(pf, bg=PANEL); self.pk_list.pack(fill='x', pady=(4, 0)); self.pk_labels = []
        ps = tk.Label(pf, text='', bg=PANEL, fg=DIM, justify='left', anchor='w', wraplength='250p'); ps.pack(fill='x'); self.steps['extra'] = add_btn, ps
        if a.sim: self.pretend(left)
        self.device = tk.Label(right, text='', bg=BACK, fg=DIM, anchor='w', justify='left', wraplength='525p'); self.device.pack(fill='x')
        gbar = tk.Frame(right, bg=PANEL, padx=10, pady=6); gbar.pack(fill='x', pady=(6, 0))
        tk.Label(gbar, text='Guitar', bg=PANEL, fg=TEXT, font=('Segoe UI Semibold', 11)).pack(side='left')
        self.g_var = tk.StringVar(); self.g_box = ttk.Combobox(gbar, textvariable=self.g_var, width=22); self.g_box.pack(side='left', padx=(8, 6))
        self.g_box.bind('<<ComboboxSelected>>', lambda _: self.pick_guitar()); self.g_box.bind('<Return>', lambda _: self.save_guitar())
        self.save_btn = ttk.Button(gbar, text='Save', width=6, command=self.save_guitar); self.save_btn.pack(side='left', padx=(0, 4))
        self.del_btn = ttk.Button(gbar, text='Delete', width=7, command=self.drop_guitar); self.del_btn.pack(side='left')
        self.g_note = tk.Label(gbar, text='', bg=PANEL, fg=DIM, anchor='w'); self.g_note.pack(side='left', padx=(8, 0), fill='x', expand=True)
        row = tk.Frame(right, bg=BACK); row.pack(fill='x', pady=8); self.read, self.top = {}, {}
        for i, k in enumerate(('Volume', 'Tone', 'At 1 kHz')):
            row.columnconfigure(i, weight=1, uniform='read'); f = tk.Frame(row, bg=PANEL, padx=14, pady=6); f.grid(row=0, column=i, sticky='nsew', padx=(0, 8 if i < 2 else 0)); tk.Label(f, text=k, bg=PANEL, fg=DIM).pack(anchor='w'); v = tk.Label(f, text='–', bg=PANEL, fg=TEXT, font=('Segoe UI Semibold', 22)); v.pack(anchor='w'); n = tk.Label(f, text='', bg=PANEL, fg=DIM); n.pack(anchor='w'); self.read[k] = v, n
            if k.lower() in im.TOPS:
                line = tk.Frame(f, bg=PANEL); line.pack(anchor='w', pady=(4, 0)); tk.Label(line, text='Full up from', bg=PANEL, fg=DIM).pack(side='left'); s = self.top[k.lower()] = tk.StringVar(value=f'{10*im.TOPS[k.lower()]:.2f}')
                tk.Spinbox(line, textvariable=s, from_=9, to=10, increment=.05, format='%.2f', width=5, state='readonly', command=self.retop, readonlybackground=BACK, fg=TEXT, buttonbackground='#3a3d43', relief='flat', highlightthickness=0).pack(side='left', padx=(6, 0))
        self.plot = tk.Canvas(right, bg=PANEL, highlightthickness=0); self.plot.pack(fill='both', expand=True)
        self.told = tk.Text(right, height=4, bg=BACK, fg=TEXT, relief='flat', wrap='word', highlightthickness=0); self.told.pack(fill='x', pady=(8, 0)); self.open(); r.after(50, self.tick)
    def pretend(self, left):
        """The simulated guitar's own knobs."""
        f = tk.Frame(left, bg=PANEL, padx=10, pady=8); f.pack(fill='x'); tk.Label(f, text='Simulated guitar', bg=PANEL, fg=LIVE, font=('Segoe UI Semibold', 11)).pack(anchor='w'); self.plug, self.playing, self.sim_pk = tk.StringVar(value='nothing'), tk.BooleanVar(), tk.StringVar(value='Bridge HB'); row = tk.Frame(f, bg=PANEL); row.pack(anchor='w')
        look = dict(bg=PANEL, fg=TEXT, selectcolor=BACK, activebackground=PANEL, activeforeground=TEXT)
        for k in ('nothing', 'resistor', 'guitar'): tk.Radiobutton(row, text=k, value=k, variable=self.plug, **look).pack(side='left')
        tk.Checkbutton(row, text='playing', variable=self.playing, **look).pack(side='left')
        prow = tk.Frame(f, bg=PANEL); prow.pack(anchor='w')
        for k in SIM_PICKUPS: tk.Radiobutton(prow, text=k, value=k, variable=self.sim_pk, **look).pack(side='left')
        self.knob = {}
        for k in ('volume', 'tone'): s = self.knob[k] = tk.Scale(f, label=k, from_=0, to=10, resolution=.1, orient='horizontal', bg=PANEL, fg=TEXT, troughcolor=BACK, highlightthickness=0, bd=0); s.set(10); s.pack(fill='x')
    def open(self):
        a = self.a
        try:
            if a.sim: self.audio = im.Simulated(playing=im.plucks(48000))
            else: self.audio = im.Interface(a.device, a.rate, (a.input, a.copy_input), (a.tone, a.copy))
        except im.Trouble as e: self.say(self.device, str(e), BAD); [b.state(['disabled']) for b, _ in self.steps.values()]; [w.state(['disabled']) for w in (self.rm_btn, self.g_box, self.save_btn, self.del_btn)]; return
        m = self.meter = im.Meter(self.audio, a.level); self.tops = m.tops(); [self.top[k].set(f'{10*x:.2f}') for k, x in self.tops.items()]; self.ohms.set(f'{m.resistor:g}'); self.say(self.device, self.audio.about)
        if m.calibrated():
            for k in ('open', 'load', 'short'): self.done.add(k); self.say(self.steps[k][1], f'Kept from {m.when}. Repeat after changing a cable or a gain knob.', GOOD)
        self.refresh_guitars(); self.refresh_pickups()
        if m.guitar is not None: self._show_guitar()
    def _show_guitar(self):
        m = self.meter; tag = f'{m.guitar_name} ({m.guitar_when})' if m.guitar_name else m.guitar_when
        self.done.add('full'); self.say(self.steps['full'][1], f'Kept from {tag}.', GOOD)
        if m.pot: self.done.add('turn'); self.say(self.steps['turn'][1], f'Kept from {tag}.', GOOD)
        else: self.done.discard('turn'); self.say(self.steps['turn'][1], '')
        self.say(self.steps['extra'][1], ''); self.report(); m.start(m.live); self.tell(link.PLAYING, **m.numbers()); self.sent_pk = m.active
    def refresh_guitars(self):
        m = self.meter; names = list(m.guitars) if m else []; self.g_box['values'] = names
        self.g_var.set(m.guitar_name or '' if m else '')
        can = bool(m and m.calibrated() and not self.busy)
        self.g_box.state(['!disabled'] if can else ['disabled'])
        self.save_btn.state(['!disabled'] if can and m.guitar is not None else ['disabled'])
        self.del_btn.state(['!disabled'] if can and m.guitar_name in m.guitars else ['disabled'])
        if not m or not m.calibrated(): self.say(self.g_note, '')
        elif m.guitar_name: self.say(self.g_note, f'Saved ({m.guitar_when})', GOOD)
        elif m.guitar is not None: self.say(self.g_note, 'Unsaved — type a name and Save', LIVE)
        elif names: self.say(self.g_note, 'Pick a saved guitar or run step 4', DIM)
        else: self.say(self.g_note, 'Run steps 4 and 5, then name and Save', DIM)
    def pick_guitar(self):
        if self.busy or not self.meter: return
        name = self.g_var.get()
        if not self.meter.select_guitar(name): return
        self.refresh_guitars(); self.refresh_pickups(); self._show_guitar(); self.root.focus()
    def save_guitar(self):
        if self.busy or not self.meter or self.meter.guitar is None: return
        name = self.g_var.get().strip() or next(f'Guitar {i}' for i in range(1, 1000) if f'Guitar {i}' not in self.meter.guitars)
        self.meter.save_guitar(name); self.refresh_guitars(); self.root.focus()
    def drop_guitar(self):
        if self.busy or not self.meter or self.meter.guitar_name not in self.meter.guitars: return
        self.meter.delete_guitar(self.meter.guitar_name); self.refresh_guitars(); self.refresh_pickups()
        if self.meter.guitar is not None: self._show_guitar()
        else:
            for q in ('full', 'turn', 'extra'): self.done.discard(q); self.say(self.steps[q][1], '')
            self.told.delete('1.0', 'end'); self.audio.play(np.zeros(1, np.float32)); self.tell(link.NOTHING); self.sent_pk = None; self.draw(None)
    def refresh_pickups(self):
        for w in self.pk_labels: w.destroy()
        self.pk_labels = []; m = self.meter
        self.steps['extra'][0].state(['!disabled'] if m and m.guitar is not None and not self.busy else ['disabled'])
        if not m or not m.pickups: self.rm_btn.state(['disabled']); return
        self.rm_btn.state(['!disabled'] if len(m.pickups) > 1 and not self.busy else ['disabled'])
        for i, p in enumerate(m.pickups):
            g = p['guitar']; active = i == m.active
            lbl = tk.Label(self.pk_list, text=f"{'▸ ' if active else '  '}{p['name']}: {g['henry']:.1f} H, {g['ohms']/1e3:.1f} k", bg=PANEL, fg=LIVE if active else DIM, anchor='w', cursor='hand2')
            lbl.pack(fill='x'); lbl.bind('<Button-1>', lambda _, i=i: self.pick(i)); lbl.bind('<Double-Button-1>', lambda _, i=i: self.rename_pickup(i)); self.pk_labels.append(lbl)
    def pick(self, i):
        if self.busy or not self.meter or i == self.meter.active: return
        self.meter.select_pickup(i); self.refresh_pickups(); self.report(); self.tell(link.PLAYING, **self.meter.numbers()); self.sent_pk = i
    def rename_pickup(self, i):
        if self.busy or not self.meter or not (0 <= i < len(self.meter.pickups)): return
        name = simpledialog.askstring('Rename pickup', 'Pickup name:', initialvalue=self.meter.pickups[i]['name'], parent=self.root)
        if name and name.strip(): self.meter.rename_pickup(i, name); self.refresh_pickups()
    def drop_pickup(self):
        if self.busy or not self.meter or len(self.meter.pickups) <= 1: return
        self.meter.remove_pickup(self.meter.active); self.refresh_pickups(); self.report(); self.tell(link.PLAYING, **self.meter.numbers()); self.sent_pk = self.meter.active
    def retop(self):
        if self.meter: self.tops = self.meter.tops({k: float(s.get())/10 for k, s in self.top.items()})
    def say(self, label, text, colour=DIM): label.configure(text=text, fg=colour)
    def begin(self, k):
        if self.busy or not self.meter: return
        if k == 'load':
            try: self.meter.resistor = float(self.ohms.get().replace(',', '.').replace(' ', '')); assert 1e3 <= self.meter.resistor <= 2e5
            except (ValueError, AssertionError): self.say(self.steps[k][1], 'Type a number of ohms from 1000 to 200000.', BAD); return
        m = self.meter
        if k != 'turn' and self.link: self.link.tell(link.SWEEPING); time.sleep(.05)   # the plugin falls silent before the first loud tone
        m.start(m.live if k == 'turn' else m.sweep); self.busy = k, time.monotonic(), []; [b.state(['disabled']) for b, _ in self.steps.values()]; [w.state(['disabled']) for w in (self.rm_btn, self.g_box, self.save_btn, self.del_btn)]
    def finish(self, k, x):
        self.busy = None; [b.state(['!disabled']) for b, _ in self.steps.values()]
        try: told = self.meter.finish(k, x); self.done.add(k); self.say(self.steps[k][1], told, GOOD)
        except im.Trouble as e: self.say(self.steps[k][1], str(e), BAD); self.done.discard(k)
        later = {'open': im.STEPS[1:]+('extra',), 'load': ('short', 'full', 'turn', 'extra'), 'short': ('full', 'turn', 'extra'), 'full': ('turn', 'extra'), 'turn': (), 'extra': ()}[k]   # what rests on this step
        if k in self.done:
            for q in later: self.done.discard(q); self.say(self.steps[q][1], '')
        self.refresh_guitars(); self.refresh_pickups()
        if self.meter.guitar is not None: self.report(); self.meter.start(self.meter.live); self.tell(link.PLAYING, **self.meter.numbers(), **(dict(volume=1., tone=1.) if k in ('full', 'extra') else {})); self.sent_pk = self.meter.active
        else: self.audio.play(np.zeros(1, np.float32)); self.tell(link.NOTHING); self.sent_pk = None
    def tell(self, mode, **numbers):
        if self.link: self.link.tell(mode, **numbers)
    def report(self):
        g = self.meter.guitar; name = im.nearest(g); h, r, c, p = im.GUITARS[name]; pot = f"{self.meter.pot/1e3:.0f} k" if self.meter.pot else 'step 5 tells'
        t = f"This guitar: {g['henry']:.2f} H, {g['ohms']/1e3:.1f} k, {g['farads']*1e12:.0f} pF with its cable, pots side by side {g['pots']/1e3:.0f} k. Volume pot: {pot}.\nNearest in the plugin: {name} ({h:g} H, {r/1e3:g} k, {c*1e12:.0f} pF, {p/1e3:.0f} k).\nFor render.exe: pickup={g['henry']:.3g}:{g['ohms']:.0f}:{g['farads']:.3g}:{g['pots']:.0f}"
        self.told.delete('1.0', 'end'); self.told.insert('1.0', t)
    def tick(self):
        try: self.work()
        except im.Trouble as e: self.say(self.device, str(e), BAD)
        self.root.after(50, self.tick)
    def work(self):
        m = self.meter
        if not m: return
        if self.a.sim:
            s = self.audio; s.plugged, s.volume, s.tone, s.play_now, s.resistor = self.plug.get(), self.knob['volume'].get()/10, self.knob['tone'].get()/10, self.playing.get(), 1e4
            s.henry, s.ohms, s.iron, s.loss, s.inner = SIM_PICKUPS[self.sim_pk.get()]
        if self.busy:
            k, began, _ = self.busy; m.feed(); need = im.SECONDS[k]; have = len(m.kept)/self.audio.rate; self.say(self.steps[k][1], f'Listening, {max(need-have, 0):.0f} s' if k != 'turn' else f'Turn the volume to 0 and back, {max(need-have, 0):.0f} s', LIVE)
            if have >= need: self.say(self.steps[k][1], 'Working it out', LIVE); self.root.update_idletasks(); self.finish(k, m.kept)
            elif time.monotonic()-began > 3*need+5: self.finish(k, m.kept[:0] if k != 'turn' else m.kept)
            return
        if m.guitar is None: self.audio.take(); self.say(self.device, self.audio.about); self.draw(None); return
        m.feed(); now = m.look(); self.say(self.device, self.audio.about+(', too loud at the moment' if m.loud else ''))
        if now is None: return
        strange = now['miss'] > im.STRANGE; self.draw(None if strange else now)
        if strange:
            for v, n in self.read.values(): v.configure(text='–'); self.say(n, '')
            self.say(self.read['Volume'][1], 'Not the guitar that was measured', BAD); return
        knob = self.knobs(now)
        if now['pickup'] != self.sent_pk: self.sent_pk = now['pickup']; self.refresh_pickups(); self.report(); self.tell(link.PLAYING, **m.numbers(), **knob)
        else: self.tell(link.PLAYING, **knob)
        z = abs(m.impedance(np.array([1000.]), **knob)[0])
        for k, q in knob.items(): self.read[k.capitalize()][0].configure(text=f'{10*q:.1f}')
        heard = lambda k: f'heard as {10*now[k]:.2f}'+('' if m.pot else ', roughly'); self.say(self.read['Volume'][1], heard('volume')); self.say(self.read['Tone'][1], heard('tone') if now['tone_heard'] else 'last heard, hidden now'); self.read['At 1 kHz'][0].configure(text=f'{z/1e3:.1f} kΩ' if z >= 1e3 else f'{z:.0f} Ω')
    def knobs(self, now): return {k: im.topped(now[k], top) for k, top in self.tops.items()}
    def draw(self, now):
        c, m = self.plot, self.meter; c.delete('all'); w, h = c.winfo_width(), c.winfo_height(); l, r, t, b = 58, w-14, 26, h-30
        if w < 200 or h < 120: return
        x = lambda f: l+(r-l)*np.log(f/20)/np.log(1000); y = lambda z: b-(b-t)*(np.log10(np.clip(z, 100, 2e6))-2)/(np.log10(2e6)-2)
        for f, s in ((20, '20'), (50, '50'), (100, '100'), (200, '200'), (500, '500'), (1000, '1k'), (2000, '2k'), (5000, '5k'), (10000, '10k'), (20000, '20k Hz')): c.create_line(x(f), t, x(f), b, fill='#33363b'); c.create_text(x(f), b+12, text=s, fill=DIM, anchor='e' if f == 20000 else 'center')
        for z, s in ((100, '100 Ω'), (1e3, '1 kΩ'), (1e4, '10 kΩ'), (1e5, '100 kΩ'), (1e6, '1 MΩ')): c.create_line(l, y(z), r, y(z), fill='#33363b'); c.create_text(l-6, y(z), text=s, fill=DIM, anchor='e')
        if m is None or m.guitar is None: c.create_text((l+r)/2, (t+b)/2, text='Steps 1 to 4 fill this in.', fill=DIM); return
        curve = lambda f, z: [q for p in zip(x(f), y(abs(z))) for q in p]; c.create_line(*curve(HERTZ, m.impedance(HERTZ)), fill=LINE, width=2); f = m.sweep.f
        seen = (f >= 20) & (f <= 20000)
        for px, py in zip(x(f[seen]), y(1/abs(m.full[seen]))): c.create_oval(px-2, py-2, px+2, py+2, outline=LINE, fill=PANEL)
        c.create_text(l+8, t-12, text='full up: dots measured, line fitted', fill=LINE, anchor='w')
        if now: c.create_line(*curve(HERTZ, m.impedance(HERTZ, **self.knobs(now))), fill=LIVE, width=3); c.create_text(r, t-12, text='now', fill=LIVE, anchor='e')
    def close(self):
        try:
            if self.audio: self.audio.close()
        finally:
            if self.link: self.link.close()
            self.root.destroy()

def show(a):
    try: import ctypes; ctypes.windll.shcore.SetProcessDpiAwareness(1)    # sharp on a scaled screen
    except (AttributeError, OSError): pass
    Window(a).root.mainloop()
