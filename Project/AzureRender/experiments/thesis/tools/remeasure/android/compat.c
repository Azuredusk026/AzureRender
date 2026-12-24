// App-local Android compatibility symbols for the off-screen driver.
// No hardware modules, tracing or native-fence interop are requested.
#include <sys/system_properties.h>
#include <string.h>
#include <errno.h>
#include <poll.h>

#ifdef HARDWARE
int hw_get_module(const char* name, void** p) { *p = 0; return -ENOENT; }
#endif
#ifdef CUTILS
int property_get(const char* n, char* p, const char* fallback) {
    int count = __system_property_get(n,p);
    if (!count && fallback) { strlcpy(p,fallback,PROP_VALUE_MAX); return strlen(p); }
    return count;
}
void atrace_init(void) {}
unsigned long atrace_get_enabled_tags(void) { return 0; }
void atrace_begin_body(const char* s) {}
void atrace_end_body(void) {}
#endif
#ifdef SYNC
int sync_wait(int fd, int t) {
    struct pollfd f = {fd, POLLIN, 0};
    int r = poll(&f, 1, t);
    if (!r) errno = ETIME;
    return r > 0 && (f.revents & POLLIN) ? 0 : -1;
}
int sync_merge(const char* n, int a, int b) { errno = ENOTSUP; return -1; }
#endif
