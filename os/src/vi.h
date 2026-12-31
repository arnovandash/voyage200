/* Mini-Vim modal editor (vi) using a contiguous gap buffer in the exec arena.
 * Adds 0 bytes to resident kernel .bss. */
#pragma once

int cmd_vi(int argc, char **argv);
