/* host/write_watch.h -- the record of written pages (write_watch.c), for the port's own files; the
   renderer's view of it is render/host.h. */
#ifndef HOST_WRITE_WATCH_H
#define HOST_WRITE_WATCH_H
#include <stdint.h>
#include "../render/host.h"
void host_write_watch_wrote(uint32_t va, uint32_t bytes);   /* counted as written now, without asking */
uint32_t host_contiguous_size(uint32_t va);                 /* a block of the Xbox's memory: its size (xbox_kernel.cpp) */
#endif
