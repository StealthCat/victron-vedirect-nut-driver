/* Advance the simulated driver's clock without sleeping in the expiry tests. */
#include <time.h>
extern time_t test_now;
#undef time
#define time(ptr) (test_now)
