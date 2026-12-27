/* what the tested files take from os/linux/misc.c (which brings SDL) */
#include <stdio.h>
#undef stderr
#undef stdout
FILE *port_stderr(void) { extern FILE *stderr; return stderr; }
FILE *port_stdout(void) { extern FILE *stdout; return stdout; }
