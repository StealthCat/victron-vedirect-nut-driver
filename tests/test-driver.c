/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "main.h"

#include <assert.h>
#include <stdarg.h>
#include <time.h>
#include <utime.h>

int upsfd, poll_interval, handling_upsdrv_shutdown;
time_t test_now;
static const char *path, *fields, *status;
static char power[32], load[32], source[32];
static int stale;

const char *getval(const char *name)
{
    return strcmp(name, "tapo_power_file") == 0 ? path : NULL;
}

void dstate_setinfo(const char *name, const char *fmt, ...)
{
    char *dst;
    va_list ap;
    if (!strcmp(name, "ups.realpower")) dst = power;
    else if (!strcmp(name, "ups.load")) dst = load;
    else if (!strcmp(name, "experimental.power.source")) dst = source;
    else return;
    va_start(ap, fmt);
    vsnprintf(dst, 32, fmt, ap);
    va_end(ap);
}

void dstate_delinfo(const char *name) { dstate_setinfo(name, "%s", ""); }
void dstate_dataok(void) { stale = 0; }
void dstate_datastale(void) { stale = 1; }
void status_set(const char *value) { status = value; }

int read_serial(char *buf, size_t len)
{
    int i, n;
    unsigned char sum = 0;
    if (!fields) return 0;
    n = snprintf(buf, len, "\r\n%s\r\nChecksum\t", fields);
    assert(n > 0 && (size_t)n < len);
    for (i = 0; i < n; ++i) sum += (unsigned char)buf[i];
    buf[n] = (char)(0u - sum);
    fields = NULL;
    return n + 1;
}

static void sample(const char *text, int age)
{
    FILE *file = fopen(path, "wb");
    struct utimbuf times;
    assert(file);
    assert(fputs(text, file) >= 0);
    assert(fclose(file) == 0);
    times.actime = times.modtime = test_now - age;
    assert(utime(path, &times) == 0);
}

static void check(const char *frame, const char *watts, const char *percent,
                  const char *expected_source, const char *expected_status)
{
    fields = frame;
    upsdrv_updateinfo();
    assert(!stale);
    assert(!strcmp(power, watts));
    assert(!strcmp(load, percent));
    assert(!strcmp(source, expected_source));
    assert(!strcmp(status, expected_status));
}

int main(int argc, char **argv)
{
    const char *discharge = "I\t-10000\r\nV\t12000\r\nP\t-150";
    const char *history = "H1\t-82000\r\nH2\t-10000\r\nH3\t-60000";
    const char *bad[] = {"", "123", "-1\n", "nan\n", "10\n20\n", "99999999999999999999\n"};
    size_t i;
    assert(argc == 2);
    test_now = time(NULL);
    upsdrv_initups();
    check(discharge, "150.0", "7.5", "", "OB");
    path = argv[1];
    upsdrv_initups();
    check(discharge, "150.0", "7.5", "victron", "OB");
    check(history, "150.0", "7.5", "victron", "OB");
    test_now += 4;
    check(history, "150.0", "7.5", "victron", "OB");
    test_now++;
    check(history, "", "", "unavailable", "OB");
    sample("500000\n", 0);
    check("I\t1000", "500.0", "25.0", "tapo", "OL");
    assert(remove(path) == 0);
    check(history, "0.0", "0.0", "victron", "OL");
    sample("500000\n", 0);
    check(discharge, "500.0", "25.0", "tapo", "OB");
    assert(remove(path) == 0);
    check(history, "150.0", "7.5", "victron", "OB");
    check(discharge, "150.0", "7.5", "victron", "OB");
    sample("0\n", 0);
    check(discharge, "0.0", "0.0", "tapo", "OB");
    sample("500000\n", 5);
    check("I\t-10000\r\nV\t12000", "120.0", "6.0", "victron", "OB");
    check(history, "120.0", "6.0", "victron", "OB");
    sample("500000\n", -60);
    check("I\t1000", "0.0", "0.0", "victron", "OL");
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        sample(bad[i], 0);
        check(discharge, "150.0", "7.5", "victron", "OB");
    }
    sample("2500000\n", 0);
    check(discharge, "2500.0", "125.0", "tapo", "OB");
    upsdrv_updateinfo();
    assert(stale); /* A live plug must never mask a lost serial feed. */
    assert(remove(path) == 0);
    check(history, "", "", "unavailable", "OB");
    check("I\t-10000", "", "", "unavailable", "OB");
    puts("Driver power failover tests passed");
    return 0;
}
