/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "main.h"

#include <assert.h>
#include <setjmp.h>
#include <stdarg.h>
#include <time.h>
#include <utime.h>

int upsfd, poll_interval, handling_upsdrv_shutdown;
time_t test_now;
static const char *path, *fields, *status;
static char power[32], load[32], source[32];
static int stale;
static char runtime[32], native[32], runtime_source[32], to_low[32], core[32];
static const char *mode, *efficiency, *shed, *reserve, *capacity, *threshold, *voltage;
static const char *status_mode;
static jmp_buf invalid_config;
static int expecting_error;

void test_fatal(void)
{
    assert(expecting_error);
    longjmp(invalid_config, 1);
}

static void reject(const char **option, const char *bad)
{
    const char *saved = *option;
    *option = bad;
    expecting_error = 1;
    if (!setjmp(invalid_config)) {
        upsdrv_initups();
        assert(0 && "configuration should have been rejected");
    }
    expecting_error = 0;
    *option = saved;
}

const char *getval(const char *name)
{
    if (!strcmp(name, "runtime_mode")) return mode;
    if (!strcmp(name, "status_mode")) return status_mode;
    if (!strcmp(name, "inverter_efficiency")) return efficiency;
    if (!strcmp(name, "runtime_shed_watts")) return shed;
    if (!strcmp(name, "runtime_reserve_soc")) return reserve;
    if (!strcmp(name, "battery_actual_capacity_ah")) return capacity;
    return strcmp(name, "tapo_power_file") == 0 ? path : NULL;
}

const char *dstate_getinfo(const char *name)
{
    if (!strcmp(name, "battery.charge.low")) return threshold;
    if (!strcmp(name, "battery.voltage.nominal")) return voltage;
    return NULL;
}

void dstate_setinfo(const char *name, const char *fmt, ...)
{
    char *dst;
    va_list ap;
    if (!strcmp(name, "ups.realpower")) dst = power;
    else if (!strcmp(name, "ups.load")) dst = load;
    else if (!strcmp(name, "experimental.power.source")) dst = source;
    else if (!strcmp(name, "battery.runtime")) dst = runtime;
    else if (!strcmp(name, "experimental.battery.runtime.native")) dst = native;
    else if (!strcmp(name, "experimental.battery.runtime.source")) dst = runtime_source;
    else if (!strcmp(name, "experimental.battery.runtime.to_low")) dst = to_low;
    else if (!strcmp(name, "experimental.battery.runtime.core")) dst = core;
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

static void estimate(const char *frame, const char *seconds, const char *basis,
                     const char *until_low, const char *after)
{
    fields = frame;
    upsdrv_updateinfo();
    assert(!stale);
    if (strcmp(runtime, seconds) || strcmp(runtime_source, basis) ||
        strcmp(to_low, until_low) || strcmp(core, after)) {
        fprintf(stderr, "runtime '%s' '%s' '%s' '%s', expected '%s' '%s' '%s' '%s'\n",
                runtime, runtime_source, to_low, core, seconds, basis, until_low, after);
        abort();
    }
}

static void test_runtime(void)
{
    const char *ol = "I\t-182\r\nP\t-2\r\nSOC\t1000\r\nTTG\t14400";
    const char *ob = "I\t-80000\r\nP\t-1000\r\nSOC\t800\r\nTTG\t14400";
    const char *history = "H1\t-123";
    sample("720000\n", 0);
    estimate(ol, "864000", "", "", "");
    assert(!strcmp(native, "864000"));
    estimate("TTG\t---", "864000", "", "", "");
    assert(!*native);
    estimate("TTG\t-1", "", "", "", "");
    mode = "load";
    threshold = "60";
    voltage = "12.8";
    shed = "500";
    reserve = "10";
    reject(&mode, "bogus");
    reject(&efficiency, "0");
    reject(&efficiency, "1.01");
    reject(&efficiency, "nan");
    reject(&shed, "-1");
    reject(&reserve, "100");
    reject(&capacity, "0");
    reject(&voltage, NULL);
    reject(&voltage, "12V");
    upsdrv_initups();
    estimate(ol, "23040", "tapo-ac", "9216", "37701");
    assert(!strcmp(status, "OL") && !strcmp(native, "864000"));
    estimate(history, "23040", "tapo-ac", "9216", "37701");
    test_now += 5;
    estimate(history, "", "unavailable", "", "");
    estimate(ol, "864000", "native", "", "");
    sample("0\n", 0);
    estimate(ol, "864000", "native", "", "");
    sample("500000\n", 0);
    estimate(ol, "33177", "tapo-ac", "13271", "");
    sample("400000\n", 0);
    estimate(ol, "41472", "tapo-ac", "16588", "");
    sample("-2000\n", 0);
    estimate(ol, "864000", "native", "", "");
    sample("720000\n", 0);
    estimate(ob, "14745", "victron-dc", "3686", "20736");
    assert(!strcmp(status, "OB") && !strcmp(power, "720.0"));
    assert(remove(path) == 0);
    estimate("I\t-80000\r\nV\t12500\r\nSOC\t800\r\nTTG\t-1",
             "14745", "victron-dc", "3686", "20736");
    assert(!*native);
    estimate("I\t-80000\r\nP\t-1000\r\nSOC\t800\r\nTTG\t2",
             "120", "native", "3686", "20736");
    estimate("TTG\t0", "0", "native", "3686", "20736");
    estimate("I\t-80000\r\nSOC\t500\r\nTTG\t12", "720", "native", "", "");
    estimate("I\t-80000\r\nP\t0\r\nSOC\t500\r\nTTG\t-1", "", "unavailable", "", "");
    estimate("I\t-80000\r\nP\t100\r\nSOC\t500\r\nTTG\t-1", "", "unavailable", "", "");
    estimate("I\t-80000\r\nP\t-1000\r\nSOC\t---\r\nTTG\t-1", "", "unavailable", "", "");
    estimate("I\t-20000\r\nP\t-250\r\nSOC\t600", "44236", "victron-dc", "0", "36864");
    estimate("I\t-20000\r\nP\t-250\r\nSOC\t500", "36864", "victron-dc", "0", "29491");
    estimate("I\t-20000\r\nP\t-250\r\nSOC\t50", "3686", "victron-dc", "0", "0");
    threshold = NULL;
    estimate(ob, "14745", "victron-dc", "", "");
    threshold = "invalid";
    estimate(ob, "14745", "victron-dc", "", "");
    threshold = "5";
    estimate(ol, "864000", "native", "", "");
    capacity = "300";
    efficiency = "0.8";
    sample("720000\n", 0);
    upsdrv_initups();
    estimate(ol, "15360", "tapo-ac", "14592", "");
    upsdrv_updateinfo();
    assert(stale);
    estimate(history, "", "unavailable", "", "");
    status_mode = "none";
    upsdrv_initups();
    estimate(ob, "864000", "native", "", "");
    assert(remove(path) == 0);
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
    test_runtime();
    puts("Driver power failover and runtime tests passed");
    return 0;
}
