/* Linux-like shell (vsh): line editing, history, Tab completion,
 * redirection (<, >, >>), sequential temp-file pipes (|), and direct V2X exec. */
#pragma once

void shell_exec_line(char *line);
void shell_loop(void);
