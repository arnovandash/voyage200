/* On-device single-pass C-subset compiler targeting as68k -> V2X.
 * All working buffers/tables live in the exec arena (0 B resident kernel .bss). */
#pragma once

/* Shell applet: cc [-S] SRC.C [-o OUT.V2X] */
int cmd_cc(int argc, char **argv);
