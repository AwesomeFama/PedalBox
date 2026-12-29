Version 4
SymbolType CELL
LINE Normal 0 -48 0 -32
LINE Normal 0 -32 -8 -28
LINE Normal -8 -28 8 -20
LINE Normal 8 -20 -8 -12
LINE Normal -8 -12 8 -4
LINE Normal 8 -4 -8 4
LINE Normal -8 4 8 12
LINE Normal 8 12 -8 20
LINE Normal -8 20 8 28
LINE Normal 8 28 0 32
LINE Normal 0 32 0 48
LINE Normal 32 0 12 0
LINE Normal 12 0 20 -6
LINE Normal 12 0 20 6
TEXT -20 -34 Right 1 H
TEXT -20 34 Right 1 L
WINDOW 0 24 -36 Left 2
WINDOW 3 24 -18 Left 2
WINDOW 39 24 22 Left 2
SYMATTR Prefix X
SYMATTR Value PB_POT_15A
SYMATTR SpiceLine Rtot=100k Wiper=0.5
SYMATTR Description Pedal Box potentiometer (pin order: low, wiper, high). Value: PB_POT_B, PB_POT_15A, PB_POT_15C, PB_POT_A, or PB_POT_C. Rename instance (e.g. Drive) to name the knob.
SYMATTR ModelFile pedalbox.lib
PIN 0 48 NONE 8
PINATTR PinName LOW
PINATTR SpiceOrder 1
PIN 32 0 NONE 8
PINATTR PinName WIPER
PINATTR SpiceOrder 2
PIN 0 -48 NONE 8
PINATTR PinName HIGH
PINATTR SpiceOrder 3
