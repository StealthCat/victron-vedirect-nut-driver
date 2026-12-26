/* Small NUT API stand-in for exercising the driver's publication path. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *name, *version, *author;
    int flags;
    void *extra[1];
} upsdrv_info_t;

#define DRV_EXPERIMENTAL 1
#define upsdebugx(...) ((void)0)
#define upslogx(...) ((void)0)
#define upslog_with_errno(...) ((void)0)
#define fatalx(...) test_fatal()
void test_fatal(void);
#define addvar(...) ((void)0)
#define testvar(name) 0
#define set_exit_flag(flag) ((void)0)
#define status_init() ((void)0)
#define status_commit() ((void)0)

extern int upsfd, poll_interval, handling_upsdrv_shutdown;
const char *getval(const char *name);
const char *dstate_getinfo(const char *name);
void dstate_setinfo(const char *name, const char *fmt, ...);
void dstate_delinfo(const char *name);
void dstate_dataok(void);
void dstate_datastale(void);
void status_set(const char *value);
void upsdrv_initups(void);
void upsdrv_updateinfo(void);
