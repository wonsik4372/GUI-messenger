/* file_io.c */
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/socket.h>
#include "file_proto.h"

int file_send_all(int fd, const void *buf, size_t n)
{
    const char *p = buf;
    while (n > 0) {
        ssize_t w = send(fd, p, n, 0);
        if (w < 0 && errno == EINTR)
            continue;
        if (w <= 0)
            return -1;
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

int file_recv_all(int fd, void *buf, size_t n)
{
    char *p = buf;
    while (n > 0) {
        ssize_t r = recv(fd, p, n, 0);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)                                  /* 0 = 상대가 연결을 닫음 */
            return -1;
        p += r;
        n -= (size_t)r;
    }
    return 0;
}

/* 한 바이트씩 읽어 '\n' 에서 멈춤. 줄 뒤에 오는 데이터를 미리 읽어 버리지 않기 위함 */
int file_recv_line(int fd, char *line, size_t max)
{
    size_t len = 0;
    char c;
    while (1) {
        ssize_t r = recv(fd, &c, 1, 0);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return -1;
        if (c == '\n')
            break;
        if (len + 1 >= max)
            return -1;
        line[len++] = c;
    }
    if (len > 0 && line[len - 1] == '\r')
        len--;
    line[len] = '\0';
    return (int)len;
}

int file_valid_room(const char *room)
{
    size_t i, n = strlen(room);
    if (n == 0 || n > FILE_ROOM_MAX || room[0] == '.')
        return 0;
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)room[i];
        if (c < 0x20 || c == 0x7f || c == ' ' || c == '/' || c == '\\')
            return 0;
    }
    return 1;
}

int file_valid_name(const char *name)
{
    size_t i, n = strlen(name);
    if (n == 0 || n > FILE_NAME_MAX || name[0] == '.')   /* ".", ".." 와 숨김 파일 거부 */
        return 0;
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c < 0x20 || c == 0x7f || c == '/' || c == '\\')
            return 0;
    }
    return 1;
}

/* 숫자 문자열 -> int. atoi() 는 오류를 알려 주지 않으므로 먼저 숫자만 9자리 이하인지 검사 */
int file_parse_size(const char *s, int *out)
{
    size_t i, n = strlen(s);
    if (n == 0 || n > 9)
        return -1;
    for (i = 0; i < n; i++)
        if (s[i] < '0' || s[i] > '9')
            return -1;
    *out = atoi(s);
    return 0;
}
