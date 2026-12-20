/** @file common/net.c  Cài đặt các tiện ích mạng; mô tả từng hàm xem common/net.h. */
#include "common/net.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

void lb_init(struct linebuf *lb)
{
    lb->n = 0;
    lb->pos = 0;
}

int lb_feed(struct linebuf *lb, const char *data, size_t n)
{
    size_t i;
    /* drop lines already taken by lb_getline so their space can be reused;
       otherwise a long-lived connection overflows after ~4 KB in total */
    if (lb->pos > 0) {
        memmove(lb->data, lb->data + lb->pos, lb->n - lb->pos);
        lb->n -= lb->pos;
        lb->pos = 0;
    }
    for (i = 0; i < n; i++) {
        if (lb->n < sizeof lb->data)
            lb->data[lb->n++] = data[i];
        else
            return 1; /* overflow: no room left */
    }
    return 0;
}

int lb_getline(struct linebuf *lb, char *out, size_t outsz)
{
    size_t i;
    if (lb->pos > lb->n)
        return 0;
    for (i = lb->pos; i < lb->n; i++) {
        if (lb->data[i] == '\n') {
            size_t len = i - lb->pos;
            if (len > 0 && lb->data[i - 1] == '\r')
                len--;
            if (len + 1 > outsz)
                return -1;
            memcpy(out, lb->data + lb->pos, len);
            out[len] = '\0';
            lb->pos = i + 1;
            if (lb->pos == lb->n) {
                lb->n = 0;
                lb->pos = 0;
            }
            return 1;
        }
    }
    return 0;
}

int send_all(int fd, const char *s)
{
    size_t len = strlen(s);
    size_t sent = 0;
    while (sent < len) {
        ssize_t r = send(fd, s + sent, len - sent, MSG_NOSIGNAL);
        if (r <= 0)
            return -1;
        sent += (size_t)r;
    }
    return (int)sent;
}

void random_hex(char *out, int nbytes)
{
    static const char hx[] = "0123456789abcdef";
    unsigned char b[32] = { 0 };
    int fd = open("/dev/urandom", O_RDONLY);
    int got = 0;
    if (fd >= 0) {
        while (got < nbytes) {
            ssize_t r = read(fd, b + got, (size_t)(nbytes - got));
            if (r <= 0)
                break;
            got += (int)r;
        }
        close(fd);
    }
    int i, j = 0;
    for (i = 0; i < nbytes; i++) {
        out[j++] = hx[b[i] >> 4];
        out[j++] = hx[b[i] & 15];
    }
    out[j] = '\0';
}
