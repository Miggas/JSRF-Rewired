/* port/host/port_log.h -- the port's log (stderr and jsrf_port.log beside the program). */
#ifndef PORT_LOG_H
#define PORT_LOG_H
#ifdef __cplusplus
extern "C" {
#endif
void port_log(const char *fmt, ...);
void port_log_named(void);           /* this run's log moved to a name of its own */
int  host_named_logs(void);          /* [debug] named_logs (settings.cpp) */
void host_named_logs_toggle(void);
#ifdef __cplusplus
}
#endif
/* Logs a stub's name the first time it runs. */
#define PORT_STUB(name) do { static int once_; if (!once_) { once_ = 1; port_log("stub: %s\n", name); } } while (0)
#endif
