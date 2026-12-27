/* os/linux/objects.h -- what a HANDLE is in the Linux build: an object with a count of its holders.
   Shared by threads.c and files.c. */
#ifndef OS_LINUX_OBJECTS_H
#define OS_LINUX_OBJECTS_H
#include <windows.h>

enum { OBJ_EVENT = 0x4F42, OBJ_THREAD, OBJ_FILE, OBJ_FIND };
typedef struct Object {
	int  kind;
	LONG holders;
} Object;

typedef struct FileObject { Object o; int fd; } FileObject;

void  object_hold(Object *o);
void  object_release(Object *o);             /* the last one frees it (threads.c) */
void  file_object_free(FileObject *f);       /* files.c */
void  find_object_free(Object *o);

/* A read that ends later (ReadFileEx): done on the reading thread, its routine called on the thread that
   asked for it, at that one's next alertable wait (threads.c) */
BOOL  async_read(FileObject *f, void *buf, DWORD bytes, LPOVERLAPPED ov, LPOVERLAPPED_COMPLETION_ROUTINE routine);

/* where the main thread's time goes outside drawing (host_io_stats, files.c) */
void  io_waited(unsigned long long from);    /* a wait of the calling thread that began then ended now */
unsigned long long io_clock(void);           /* 0 on any other thread than the main one */
#endif
