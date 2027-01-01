; hotpad.asm: 64KB between the hot and the other code (see tools/lesplit.c)
segment PAD_TEXT public align=16 class=CODE USE32
global hotpad_
hotpad_: times 65536 nop
