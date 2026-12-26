#define ser_open(path) 0
#define ser_close(...) ((void)0)
#define ser_set_speed(...) ((void)0)
#define ser_get_buf(fd, buf, len, sec, usec) read_serial(buf, len)
int read_serial(char *buf, size_t len);
