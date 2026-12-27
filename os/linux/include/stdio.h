/* os/linux/include/stdio.h -- the C library's, but for stderr and stdout: those are asked for (misc.c).
   Named directly, they would be copied into the program, as is usual for one that isn't position-
   independent, and all of glibc's variables with them: in Zig's stand-in for the library, which we link with,
   every one has the same address. The copies then hide the real ones from glibc itself. */
#include_next <stdio.h>
#ifndef PORT_STDIO_H
#define PORT_STDIO_H
#ifdef __cplusplus
extern "C" {
#endif
FILE *port_stderr(void);
FILE *port_stdout(void);
#ifdef __cplusplus
}
#endif
#undef stderr
#undef stdout
#define stderr port_stderr()
#define stdout port_stdout()
#endif
