Version 4
SymbolType CELL
LINE Normal -32 0 -16 0
LINE Normal 16 0 32 0
LINE Normal -14 -2 14 -14
CIRCLE Normal -18 -2 -14 2
CIRCLE Normal 14 -2 18 2
WINDOW 0 0 -24 Center 2
WINDOW 3 0 16 Center 2
WINDOW 39 0 32 Center 2
SYMATTR Prefix X
SYMATTR Value PB_SW
SYMATTR SpiceLine Closed=1
SYMATTR Description Pedal Box toggle switch contact. Set Closed=1 (closed) or Closed=0 (open) for LTspice; rename instance (e.g. Clip) to name the switch.
SYMATTR ModelFile pedalbox.lib
PIN -32 0 NONE 8
PINATTR PinName A
PINATTR SpiceOrder 1
PIN 32 0 NONE 8
PINATTR PinName B
PINATTR SpiceOrder 2
