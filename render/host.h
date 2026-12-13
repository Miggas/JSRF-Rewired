/* render/host.h -- what the renderer takes from the program around it (the port: host/), beside
 * the menu and overlay hooks render.c and overlay.h declare where they use them. */
#ifndef RENDER_HOST_H
#define RENDER_HOST_H
#include <stddef.h>
#include <stdint.h>

/* The Xbox's addresses as the program's: 0 in the port (a 32-bit process whose addresses are the
 * Xbox's) */
ptrdiff_t xbox_GetMemoryOffset(void);

/* Write-watch on the Xbox's memory, to tell a changed texture without hashing it: off in the port
 * (xbox_gw_enabled is 0), so textures are hashed */
typedef struct { uint32_t count, sum; int ok; } XboxGwMark;
int  xbox_gw_enabled(void);
void xbox_gw_mark(uint32_t va, uint32_t bytes, XboxGwMark *m);
int  xbox_gw_clean(uint32_t va, uint32_t bytes, XboxGwMark *m);
void xbox_gw_host_write(const void *host, size_t len, int begin);
void xbox_gw_stats(uint64_t *faults, uint64_t *protects, uint64_t *marks);

#endif
