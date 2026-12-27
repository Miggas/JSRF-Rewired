/* os/linux/threads.c -- Win32's threads, events, waits and critical sections for the Linux build, on
   pthreads.

   Events and waits: one lock for all of them, and a list of the threads waiting. Whoever sets an event
   looks through the list and hands it to a waiter, so an automatic event goes to one thread and
   PulseEvent to those waiting at that moment (the vertical blank, src/D3D/d3d_device.cpp). There are
   some ten threads.

   Suspending a thread: a signal to it, whose handler waits until the count is back to 0. SuspendThread
   returns once the thread stands still, as on Windows. A thread is never stopped while it holds this
   file's lock, as whoever suspends it holds that.

   Priorities are remembered, as the game reads its own back, and otherwise left alone: a program without
   privileges can only lower one, and never raise it again. */
#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <linux/futex.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include <sched.h>
#include "objects.h"

typedef struct Event { Object o; int manual, set; } Event;

typedef struct Apc {
	struct Apc *next;
	LPOVERLAPPED_COMPLETION_ROUTINE routine;
	DWORD error, bytes;
	LPOVERLAPPED ov;
} Apc;

typedef struct Thread {
	Object o;
	pthread_t pthread;
	DWORD tid;
	volatile int started, ended;
	DWORD code;
	int priority;
	LPTHREAD_START_ROUTINE start;
	LPVOID arg;
	jmp_buf out;                      /* ExitThread's way back to thread_main */
	/* suspending */
	volatile int suspended;           /* the count, and what the signal's handler waits on */
	volatile int stopped;             /* it stands still in the handler */
	/* waiting */
	pthread_cond_t wake;
	Object *const *waits;             /* NULL when it isn't waiting */
	DWORD count, result;
	BOOL all, alertable;
	int granted;
	struct Thread *next_waiter;
	Apc *apcs, **apcs_end;
} Thread;

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static Thread *s_waiters;
static __thread Thread *t_self;
static __thread DWORD t_error;

#define SIG_SUSPEND SIGUSR2
#define PSEUDO_THREAD  ((HANDLE)-2)
#define PSEUDO_PROCESS ((HANDLE)-1)

DWORD WINAPI GetLastError(void) { return t_error; }
void  WINAPI SetLastError(DWORD error) { t_error = error; }

static int futex(volatile int *at, int op, int value) { return (int)syscall(SYS_futex, at, op | FUTEX_PRIVATE_FLAG, value, NULL, NULL, 0); }

/* ---- objects ---- */
void object_hold(Object *o) { InterlockedIncrement(&o->holders); }
void object_release(Object *o)
{
	if (InterlockedDecrement(&o->holders) != 0)
		return;
	switch (o->kind) {
	case OBJ_FILE: file_object_free((FileObject *)o); return;
	case OBJ_FIND: find_object_free(o); return;
	case OBJ_THREAD: pthread_cond_destroy(&((Thread *)o)->wake); break;
	}
	o->kind = 0;
	free(o);
}
/* A handle: the slot from bit 2 on (Windows' are multiples of 4), above it how often the slot was given */
#define SLOT_BITS 14
#define SLOTS     (1u << SLOT_BITS)
#define TURN_BITS (31 - 2 - SLOT_BITS)       /* never negative: -1 and -2 mean other things */
static struct { Object *o; unsigned turn; } s_slot[SLOTS];     /* changed with s_lock held */

HANDLE object_handle(Object *o)
{
	static unsigned last;
	unsigned i, at = 0;
	pthread_mutex_lock(&s_lock);
	for (i = 1; i < SLOTS; i++) {
		at = (last + i) % SLOTS;
		if (at != 0 && s_slot[at].o == NULL)
			break;
	}
	if (i == SLOTS) {
		pthread_mutex_unlock(&s_lock);
		t_error = ERROR_NOT_ENOUGH_MEMORY;
		return NULL;
	}
	last = at;
	s_slot[at].o = o;
	s_slot[at].turn = (s_slot[at].turn + 1) & ((1u << TURN_BITS) - 1);
	at |= s_slot[at].turn << SLOT_BITS;
	pthread_mutex_unlock(&s_lock);
	return (HANDLE)(ULONG_PTR)(at << 2);
}
/* the slot of a handle that stands for an object, or 0 */
static unsigned slot_of(HANDLE h)
{
	const unsigned v = (unsigned)(ULONG_PTR)h, at = v >> 2 & (SLOTS - 1);
	return !(v & 3) && !(v >> 31) && s_slot[at].o != NULL && s_slot[at].turn == v >> (2 + SLOT_BITS) ? at : 0;
}
Object *object_of(HANDLE h, int kind)
{
	const unsigned at = slot_of(h);
	Object *o = at ? s_slot[at].o : NULL;
	if (o != NULL && o->kind == kind)
		return o;
	t_error = ERROR_INVALID_HANDLE;
	return NULL;
}
BOOL WINAPI CloseHandle(HANDLE h)
{
	Object *o = NULL;
	unsigned at;
	if (h == PSEUDO_THREAD || h == PSEUDO_PROCESS)
		return TRUE;
	pthread_mutex_lock(&s_lock);
	at = slot_of(h);
	if (at) {
		o = s_slot[at].o;
		s_slot[at].o = NULL;
	}
	pthread_mutex_unlock(&s_lock);
	if (o == NULL) {
		t_error = ERROR_INVALID_HANDLE;
		return FALSE;
	}
	object_release(o);
	return TRUE;
}

/* ---- threads ---- */
static Thread *thread_new(void)
{
	pthread_condattr_t a;
	Thread *t = calloc(1, sizeof *t);
	t->o.kind = OBJ_THREAD;
	t->o.holders = 1;
	t->apcs_end = &t->apcs;
	pthread_condattr_init(&a);
	pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
	pthread_cond_init(&t->wake, &a);
	pthread_condattr_destroy(&a);
	return t;
}
/* the calling thread's; one this file didn't start (the main one, SDL's) gets its own at first use */
static Thread *self(void)
{
	if (t_self == NULL) {
		t_self = thread_new();
		t_self->pthread = pthread_self();
		t_self->tid = (DWORD)syscall(SYS_gettid);
		t_self->started = 1;
	}
	return t_self;
}
static Thread *thread_of(HANDLE h) { return h == PSEUDO_THREAD ? self() : (Thread *)object_of(h, OBJ_THREAD); }

static void stand_still(Thread *t)
{
	int n;
	t->stopped = 1;
	futex(&t->stopped, FUTEX_WAKE, INT_MAX);
	while ((n = t->suspended) > 0)
		futex(&t->suspended, FUTEX_WAIT, n);
	t->stopped = 0;
}
static void on_suspend(int sig)
{
	const int was = errno;
	(void)sig;
	if (t_self != NULL && t_self->suspended > 0)
		stand_still(t_self);
	errno = was;
}

static void grant_all_waiting(void);

static void *thread_main(void *arg)
{
	Thread *t = arg;
	t_self = t;
	t->tid = (DWORD)syscall(SYS_gettid);
	t->started = 1;
	futex(&t->started, FUTEX_WAKE, INT_MAX);
	if (t->suspended > 0)
		stand_still(t);
	if (setjmp(t->out) == 0)
		t->code = t->start(t->arg);
	pthread_mutex_lock(&s_lock);
	t->ended = 1;
	grant_all_waiting();
	pthread_mutex_unlock(&s_lock);
	t_self = NULL;
	object_release(&t->o);
	return NULL;
}

HANDLE WINAPI CreateThread(LPSECURITY_ATTRIBUTES sa, SIZE_T stack, LPTHREAD_START_ROUTINE start, LPVOID arg, DWORD flags, LPDWORD id)
{
	static volatile LONG ready;
	pthread_attr_t a;
	Thread *t;
	HANDLE h;
	(void)sa;
	if (!InterlockedExchange(&ready, 1)) {
		struct sigaction on = { 0 };
		on.sa_handler = on_suspend;
		on.sa_flags = SA_RESTART;
		sigaction(SIG_SUSPEND, &on, NULL);
	}
	t = thread_new();
	t->start = start;
	t->arg = arg;
	t->suspended = flags & CREATE_SUSPENDED ? 1 : 0;
	h = object_handle(&t->o);
	if (h == NULL) {
		object_release(&t->o);
		return NULL;
	}
	object_hold(&t->o);               /* the thread's own, while it runs */
	pthread_attr_init(&a);
	pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
	pthread_attr_setstacksize(&a, stack > 1u << 20 ? stack : 1u << 20);   /* Windows' default */
	if (pthread_create(&t->pthread, &a, thread_main, t) != 0) {
		pthread_attr_destroy(&a);
		object_release(&t->o);
		CloseHandle(h);
		t_error = ERROR_NOT_ENOUGH_MEMORY;
		return NULL;
	}
	pthread_attr_destroy(&a);
	while (!t->started)               /* its id is known once it runs */
		futex(&t->started, FUTEX_WAIT, 0);
	if (id != NULL)
		*id = t->tid;
	return h;
}

void WINAPI ExitThread(DWORD code)
{
	Thread *t = self();
	if (t->start == NULL)             /* the main thread: the program goes with it, as nothing else would end it */
		exit((int)code);
	t->code = code;
	longjmp(t->out, 1);
}

DWORD WINAPI SuspendThread(HANDLE h)
{
	Thread *t = thread_of(h);
	int was;
	if (t == NULL)
		return (DWORD)-1;
	pthread_mutex_lock(&s_lock);
	was = __sync_fetch_and_add(&t->suspended, 1);
	if (t == t_self) {
		pthread_mutex_unlock(&s_lock);
		if (was == 0)
			stand_still(t);
		return (DWORD)was;
	}
	if (was == 0 && !t->ended) {
		pthread_kill(t->pthread, SIG_SUSPEND);
		while (!t->stopped && !t->ended)
			futex(&t->stopped, FUTEX_WAIT, 0);
	}
	pthread_mutex_unlock(&s_lock);
	return (DWORD)was;
}

DWORD WINAPI ResumeThread(HANDLE h)
{
	Thread *t = thread_of(h);
	int was;
	if (t == NULL)
		return (DWORD)-1;
	do {
		was = t->suspended;
		if (was == 0)
			return 0;
	} while (!__sync_bool_compare_and_swap(&t->suspended, was, was - 1));
	if (was == 1)
		futex(&t->suspended, FUTEX_WAKE, INT_MAX);
	return (DWORD)was;
}

BOOL WINAPI SetThreadPriority(HANDLE h, int priority)
{
	Thread *t = thread_of(h);
	if (t == NULL)
		return FALSE;
	t->priority = priority;
	return TRUE;
}
int WINAPI GetThreadPriority(HANDLE h)
{
	Thread *t = thread_of(h);
	return t == NULL ? THREAD_PRIORITY_ERROR_RETURN : t->priority;
}
BOOL WINAPI SetThreadPriorityBoost(HANDLE h, BOOL disable) { (void)disable; return thread_of(h) != NULL; }
BOOL WINAPI GetExitCodeThread(HANDLE h, LPDWORD code)
{
	Thread *t = thread_of(h);
	if (t == NULL)
		return FALSE;
	*code = t->ended ? t->code : STILL_ACTIVE;
	return TRUE;
}
HANDLE WINAPI GetCurrentThread(void) { return PSEUDO_THREAD; }
DWORD  WINAPI GetCurrentThreadId(void) { return self()->tid; }
HANDLE WINAPI GetCurrentProcess(void) { return PSEUDO_PROCESS; }
DWORD  WINAPI GetCurrentProcessId(void) { return (DWORD)getpid(); }
BOOL   WINAPI TerminateProcess(HANDLE process, UINT code) { (void)process; _exit((int)code); }
BOOL   WINAPI SwitchToThread(void) { sched_yield(); return TRUE; }

/* ---- waits (with s_lock held, but for wait_for) ---- */
static int is_set(const Object *o)
{
	return o->kind == OBJ_EVENT ? ((Event *)o)->set : o->kind == OBJ_THREAD ? ((Thread *)o)->ended : 0;
}
static void take(Object *o)
{
	Event *e = (Event *)o;
	if (e->o.kind == OBJ_EVENT && !e->manual)
		e->set = 0;
}
/* gives the thread what it waits for, if that is there */
static int grant(Thread *t)
{
	DWORD i;
	if (t->granted)
		return 1;
	if (t->all && t->count > 1) {
		for (i = 0; i < t->count; i++)
			if (!is_set(t->waits[i]))
				break;
		if (i == t->count) {
			for (i = 0; i < t->count; i++)
				take(t->waits[i]);
			t->result = WAIT_OBJECT_0;
			t->granted = 1;
		}
	} else {
		for (i = 0; i < t->count; i++)
			if (is_set(t->waits[i])) {
				take(t->waits[i]);
				t->result = WAIT_OBJECT_0 + i;
				t->granted = 1;
				break;
			}
	}
	if (!t->granted && t->alertable && t->apcs != NULL) {
		t->result = WAIT_IO_COMPLETION;
		t->granted = 1;
	}
	return t->granted;
}
static void grant_all_waiting(void)
{
	Thread *t;
	for (t = s_waiters; t != NULL; t = t->next_waiter)
		if (!t->granted && grant(t))
			pthread_cond_signal(&t->wake);
}

static DWORD wait_for(const HANDLE *h, DWORD count, BOOL all, DWORD ms, BOOL alertable)
{
	Thread *t = self(), **at;
	const unsigned long long from = io_clock();
	struct timespec until;
	Object *o[MAXIMUM_WAIT_OBJECTS];
	DWORD i, result;
	Apc *a, *next;
	if (ms != INFINITE) {
		clock_gettime(CLOCK_MONOTONIC, &until);
		until.tv_sec += ms / 1000;
		until.tv_nsec += (long)(ms % 1000) * 1000000;
		if (until.tv_nsec >= 1000000000) {
			until.tv_nsec -= 1000000000;
			until.tv_sec++;
		}
	}
	pthread_mutex_lock(&s_lock);
	for (i = 0; i < count; i++) {
		const unsigned at = i < MAXIMUM_WAIT_OBJECTS ? slot_of(h[i]) : 0;
		if (!at || (s_slot[at].o->kind != OBJ_EVENT && s_slot[at].o->kind != OBJ_THREAD)) {
			pthread_mutex_unlock(&s_lock);
			while (i-- > 0)
				object_release(o[i]);
			t_error = ERROR_INVALID_HANDLE;
			return WAIT_FAILED;
		}
		o[i] = s_slot[at].o;
		object_hold(o[i]);            /* it stays while it is waited for, closed or not */
	}
	t->waits = o;
	t->count = count;
	t->all = all;
	t->alertable = alertable;
	t->granted = 0;
	if (!grant(t) && ms != 0) {
		/* at the end: the one that has waited longest is served first */
		for (at = &s_waiters; *at != NULL; at = &(*at)->next_waiter)
			;
		*at = t;
		t->next_waiter = NULL;
		while (!t->granted) {
			if (ms == INFINITE)
				pthread_cond_wait(&t->wake, &s_lock);
			else if (pthread_cond_timedwait(&t->wake, &s_lock, &until) == ETIMEDOUT)
				break;
		}
		for (at = &s_waiters; *at != t; at = &(*at)->next_waiter)
			;
		*at = t->next_waiter;
	}
	result = t->granted ? t->result : WAIT_TIMEOUT;
	t->waits = NULL;
	a = NULL;
	if (result == WAIT_IO_COMPLETION) {
		a = t->apcs;
		t->apcs = NULL;
		t->apcs_end = &t->apcs;
	}
	pthread_mutex_unlock(&s_lock);
	for (i = 0; i < count; i++)
		object_release(o[i]);
	if (from)
		io_waited(from);
	for (; a != NULL; a = next) {
		next = a->next;
		a->routine(a->error, a->bytes, a->ov);
		free(a);
	}
	return result;
}

DWORD WINAPI WaitForSingleObject(HANDLE h, DWORD ms) { return wait_for(&h, 1, FALSE, ms, FALSE); }
DWORD WINAPI WaitForSingleObjectEx(HANDLE h, DWORD ms, BOOL alertable) { return wait_for(&h, 1, FALSE, ms, alertable); }
DWORD WINAPI WaitForMultipleObjects(DWORD count, const HANDLE *h, BOOL all, DWORD ms) { return wait_for(h, count, all, ms, FALSE); }
DWORD WINAPI WaitForMultipleObjectsEx(DWORD count, const HANDLE *h, BOOL all, DWORD ms, BOOL alertable) { return wait_for(h, count, all, ms, alertable); }

DWORD WINAPI SleepEx(DWORD ms, BOOL alertable)
{
	if (ms == 0 && !alertable) {
		sched_yield();
		return 0;
	}
	return wait_for(NULL, 0, FALSE, ms, alertable) == WAIT_IO_COMPLETION ? WAIT_IO_COMPLETION : 0;
}
void WINAPI Sleep(DWORD ms) { SleepEx(ms, FALSE); }

/* ---- events ---- */
HANDLE WINAPI CreateEventA(LPSECURITY_ATTRIBUTES sa, BOOL manual, BOOL set, LPCSTR name)
{
	Event *e = calloc(1, sizeof *e);
	HANDLE h;
	(void)sa; (void)name;
	e->o.kind = OBJ_EVENT;
	e->o.holders = 1;
	e->manual = manual != 0;
	e->set = set != 0;
	h = object_handle(&e->o);
	if (h == NULL)
		object_release(&e->o);
	return h;
}
static BOOL event_to(HANDLE h, int set, int pulse)
{
	Event *e = (Event *)object_of(h, OBJ_EVENT);
	if (e == NULL)
		return FALSE;
	pthread_mutex_lock(&s_lock);
	e->set = set;
	if (set)
		grant_all_waiting();
	if (pulse)
		e->set = 0;
	pthread_mutex_unlock(&s_lock);
	return TRUE;
}
BOOL WINAPI SetEvent(HANDLE h) { return event_to(h, 1, 0); }
BOOL WINAPI ResetEvent(HANDLE h) { return event_to(h, 0, 0); }
BOOL WINAPI PulseEvent(HANDLE h) { return event_to(h, 1, 1); }

/* ---- reads that end later ---- */
typedef struct Read {
	struct Read *next;
	FileObject *file;
	void *buf;
	DWORD bytes;
	LPOVERLAPPED ov;
	LPOVERLAPPED_COMPLETION_ROUTINE routine;
	Thread *asked;
} Read;
static pthread_mutex_t s_read_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_read_wake = PTHREAD_COND_INITIALIZER;
static Read *s_reads, **s_reads_end = &s_reads;
static int s_reader;

static void *reader(void *unused)
{
	(void)unused;
	pthread_setname_np(pthread_self(), "file reads");
	for (;;) {
		Read *r;
		Apc *a;
		DWORD done = 0;
		int error = 0;
		pthread_mutex_lock(&s_read_lock);
		while (s_reads == NULL)
			pthread_cond_wait(&s_read_wake, &s_read_lock);
		r = s_reads;
		s_reads = r->next;
		if (s_reads == NULL)
			s_reads_end = &s_reads;
		pthread_mutex_unlock(&s_read_lock);
		while (done < r->bytes) {
			const ssize_t n = pread64(r->file->fd, (char *)r->buf + done, r->bytes - done,
			                          (off64_t)(((ULONGLONG)r->ov->OffsetHigh << 32 | r->ov->Offset) + done));
			if (n < 0 && errno == EINTR)
				continue;
			if (n < 0)
				error = ERROR_READ_FAULT;
			if (n <= 0)
				break;
			done += (DWORD)n;
		}
		if (!error && done == 0 && r->bytes != 0)
			error = ERROR_HANDLE_EOF;
		r->ov->InternalHigh = done;
		__atomic_store_n(&r->ov->Internal, (ULONG_PTR)error, __ATOMIC_RELEASE);
		a = calloc(1, sizeof *a);
		a->routine = r->routine;
		a->error = (DWORD)error;
		a->bytes = done;
		a->ov = r->ov;
		pthread_mutex_lock(&s_lock);
		*r->asked->apcs_end = a;
		r->asked->apcs_end = &a->next;
		grant_all_waiting();
		pthread_mutex_unlock(&s_lock);
		object_release(&r->file->o);
		object_release(&r->asked->o);
		free(r);
	}
	return NULL;
}

BOOL async_read(FileObject *f, void *buf, DWORD bytes, LPOVERLAPPED ov, LPOVERLAPPED_COMPLETION_ROUTINE routine)
{
	Read *r = calloc(1, sizeof *r);
	r->file = f;
	r->buf = buf;
	r->bytes = bytes;
	r->ov = ov;
	r->routine = routine;
	r->asked = self();
	object_hold(&f->o);
	object_hold(&r->asked->o);
	ov->Internal = 0x103;             /* STATUS_PENDING */
	ov->InternalHigh = 0;
	pthread_mutex_lock(&s_read_lock);
	if (!s_reader) {
		pthread_t t;
		s_reader = 1;
		if (pthread_create(&t, NULL, reader, NULL) == 0)
			pthread_detach(t);
	}
	*s_reads_end = r;
	s_reads_end = &r->next;
	pthread_cond_signal(&s_read_wake);
	pthread_mutex_unlock(&s_read_lock);
	return TRUE;
}

/* ---- critical sections: LockCount is the lock (0 free, 1 held, 2 held and waited for) ---- */
void WINAPI InitializeCriticalSection(LPCRITICAL_SECTION cs) { memset(cs, 0, sizeof *cs); }
void WINAPI DeleteCriticalSection(LPCRITICAL_SECTION cs) { memset(cs, 0, sizeof *cs); }
static __thread HANDLE t_owner;
static HANDLE owner(void)
{
	if (t_owner == NULL)
		t_owner = (HANDLE)(ULONG_PTR)syscall(SYS_gettid);
	return t_owner;
}
static int cs_try(LPCRITICAL_SECTION cs)
{
	if (cs->OwningThread == owner()) {
		cs->RecursionCount++;
		return 1;
	}
	if (!__sync_bool_compare_and_swap(&cs->LockCount, 0, 1))
		return 0;
	cs->OwningThread = owner();
	cs->RecursionCount = 1;
	return 1;
}
BOOL WINAPI TryEnterCriticalSection(LPCRITICAL_SECTION cs) { return cs_try(cs); }
void WINAPI EnterCriticalSection(LPCRITICAL_SECTION cs)
{
	int spin;
	for (spin = 0; spin < 100; spin++) {
		if (cs_try(cs))
			return;
		__builtin_ia32_pause();
	}
	while (__atomic_exchange_n(&cs->LockCount, 2, __ATOMIC_ACQUIRE) != 0)
		futex((volatile int *)&cs->LockCount, FUTEX_WAIT, 2);
	cs->OwningThread = owner();
	cs->RecursionCount = 1;
}
void WINAPI LeaveCriticalSection(LPCRITICAL_SECTION cs)
{
	if (--cs->RecursionCount > 0)
		return;
	cs->OwningThread = NULL;
	if (__atomic_exchange_n(&cs->LockCount, 0, __ATOMIC_RELEASE) == 2)
		futex((volatile int *)&cs->LockCount, FUTEX_WAKE, 1);
}

/* ---- the clock: in 100 ns, as Windows counts today ---- */
static unsigned long long ticks(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (unsigned long long)t.tv_sec * 10000000u + (unsigned long long)t.tv_nsec / 100u;
}
BOOL  WINAPI QueryPerformanceCounter(LARGE_INTEGER *count) { count->QuadPart = (LONGLONG)ticks(); return TRUE; }
BOOL  WINAPI QueryPerformanceFrequency(LARGE_INTEGER *frequency) { frequency->QuadPart = 10000000; return TRUE; }
DWORD WINAPI GetTickCount(void) { return (DWORD)(ticks() / 10000u); }
ULONGLONG WINAPI GetTickCount64(void) { return ticks() / 10000u; }
void  WINAPI GetLocalTime(LPSYSTEMTIME st)
{
	struct timespec now;
	struct tm t;
	clock_gettime(CLOCK_REALTIME, &now);
	localtime_r(&now.tv_sec, &t);
	st->wYear = (WORD)(t.tm_year + 1900);
	st->wMonth = (WORD)(t.tm_mon + 1);
	st->wDayOfWeek = (WORD)t.tm_wday;
	st->wDay = (WORD)t.tm_mday;
	st->wHour = (WORD)t.tm_hour;
	st->wMinute = (WORD)t.tm_min;
	st->wSecond = (WORD)t.tm_sec;
	st->wMilliseconds = (WORD)(now.tv_nsec / 1000000);
}
