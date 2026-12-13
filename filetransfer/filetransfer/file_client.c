/* file_client.c */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "file_client.h"

/* err 에 안전하게 복사 (길면 잘라냄) */
static void set_err(char *err, size_t errlen, const char *msg)
{
    size_t i;
    if (!err || errlen == 0)
        return;
    for (i = 0; i + 1 < errlen && msg[i]; i++)
        err[i] = msg[i];
    err[i] = '\0';
}

/* 요청 한 건당 연결 하나. 실패하면 -1 */
static int open_conn(const char *host, int port, char *err, size_t errlen)
{
    struct sockaddr_in serv_addr;
    int csock;

    if ((csock = socket(AF_INET, SOCK_STREAM, 0)) == -1) {
        set_err(err, errlen, "소켓을 만들 수 없습니다");
        return -1;
    }
    memset(&serv_addr, 0, sizeof(serv_addr));
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_port = htons(port);
    if (inet_pton(AF_INET, host, &serv_addr.sin_addr) != 1) {     
        close(csock);
        set_err(err, errlen, "서버 주소는 IPv4 주소(예: 192.168.0.10)로 입력하세요");
        return -1;
    }
    if (connect(csock, (struct sockaddr *)&serv_addr, sizeof(serv_addr)) == -1) {
        close(csock);
        set_err(err, errlen, "파일 서버에 연결할 수 없습니다 (file_server 가 실행 중인지, 포트가 맞는지 확인)");
        return -1;
    }
    return csock;
}

/* 서버 응답 줄이 expect 로 시작하면 0. "ERR ..." 이면 사유를 err 에 복사 */
static int check_reply(const char *line, const char *expect, char *err, size_t errlen)
{
    if (strstr(line, expect) == line)                 /* 줄이 expect 로 시작하는지 */
        return 0;
    if (strstr(line, "ERR ") == line)
        set_err(err, errlen, line + 4);
    else
        set_err(err, errlen, "서버 응답이 올바르지 않습니다");
    return -1;
}

static int send_text(int fd, const char *text)
{
    return file_send_all(fd, text, strlen(text));
}

int fx_upload(const char *host, int port, const char *room, const char *path,
              char *err, size_t errlen)
{
    char line[FILE_LINE_MAX], buf[FILE_CHUNK], head[FILE_LINE_MAX + 64];
    const char *name, *slash;
    struct stat st;
    int in, fd, sent = 0, ret = -1;
    ssize_t r;

    err[0] = '\0';
    if (!file_valid_room(room)) {
        set_err(err, errlen, "방 이름이 올바르지 않습니다");
        return -1;
    }
    if (stat(path, &st) == -1 || !S_ISREG(st.st_mode)) {
        set_err(err, errlen, "일반 파일만 보낼 수 있습니다");
        return -1;
    }
    if (st.st_size > FILE_SIZE_MAX) {
        set_err(err, errlen, "10MB 를 넘는 파일은 보낼 수 없습니다");
        return -1;
    }
    name = path;                                    /* 경로에서 마지막 '/' 뒤가 파일 이름 */
    while ((slash = strchr(name, '/')) != NULL)
        name = slash + 1;
    if (!file_valid_name(name)) {
        set_err(err, errlen, "파일 이름이 올바르지 않습니다 (숨김 파일, 너무 긴 이름 등)");
        return -1;
    }
    if ((in = open(path, O_RDONLY)) == -1) {
        set_err(err, errlen, "파일을 열 수 없습니다");
        return -1;
    }
    if ((fd = open_conn(host, port, err, errlen)) == -1) {
        close(in);
        return -1;
    }
    sprintf(head, "UPLOAD %s %d %s\n", room, (int)st.st_size, name);
    if (send_text(fd, head) == -1) {
        set_err(err, errlen, "요청을 보내지 못했습니다");
        goto done;
    }
    if (file_recv_line(fd, line, sizeof(line)) == -1) {
        set_err(err, errlen, "서버 응답을 받지 못했습니다");
        goto done;
    }
    if (check_reply(line, "READY", err, errlen) == -1)
        goto done;

    while ((r = read(in, buf, sizeof(buf))) > 0) {
        if (file_send_all(fd, buf, (size_t)r) == -1) {
            set_err(err, errlen, "전송 중 연결이 끊어졌습니다");
            goto done;
        }
        sent += (int)r;
    }
    if (r < 0 || sent != (int)st.st_size) {
        set_err(err, errlen, "파일을 읽는 중 오류가 발생했습니다 (전송 중 파일이 바뀌었는지 확인)");
        goto done;
    }
    if (file_recv_line(fd, line, sizeof(line)) == -1) {
        set_err(err, errlen, "서버가 저장 완료를 확인해 주지 않았습니다");
        goto done;
    }
    if (check_reply(line, "OK", err, errlen) == -1)
        goto done;
    ret = 0;
done:
    close(in);
    close(fd);
    return ret;
}

int fx_list(const char *host, int port, const char *room,
            fx_entry *list, int *count, char *err, size_t errlen)
{
    char line[FILE_LINE_MAX], req[FILE_LINE_MAX];
    int fd, n, i, ret = -1;
    char *sp;

    err[0] = '\0';
    *count = 0;
    if (!file_valid_room(room)) {
        set_err(err, errlen, "방 이름이 올바르지 않습니다");
        return -1;
    }
    if ((fd = open_conn(host, port, err, errlen)) == -1)
        return -1;
    sprintf(req, "LIST %s\n", room);
    if (send_text(fd, req) == -1 || file_recv_line(fd, line, sizeof(line)) == -1) {
        set_err(err, errlen, "서버와 통신하지 못했습니다");
        goto done;
    }
    if (check_reply(line, "OK ", err, errlen) == -1)
        goto done;
    n = atoi(line + 3);
    if (n < 0 || n > FX_MAX_LIST) {
        set_err(err, errlen, "서버 응답이 올바르지 않습니다");
        goto done;
    }
    for (i = 0; i < n; i++) {
        if (file_recv_line(fd, line, sizeof(line)) == -1 || (sp = strchr(line, ' ')) == NULL
            || strlen(sp + 1) > FILE_NAME_MAX) {
            set_err(err, errlen, "목록을 끝까지 받지 못했습니다");
            goto done;
        }
        *sp = '\0';
        list[i].size = atoi(line);
        strcpy(list[i].name, sp + 1);
    }
    *count = n;
    ret = 0;
done:
    close(fd);
    return ret;
}

int fx_download(const char *host, int port, const char *room, const char *name,
                const char *dest_path, char *err, size_t errlen)
{
    char line[FILE_LINE_MAX], buf[FILE_CHUNK], req[FILE_LINE_MAX + 64];
    int size, left, want, fd, out = -1, ret = -1;

    err[0] = '\0';
    if (!file_valid_room(room) || !file_valid_name(name)) {
        set_err(err, errlen, "방 또는 파일 이름이 올바르지 않습니다");
        return -1;
    }
    if ((fd = open_conn(host, port, err, errlen)) == -1)
        return -1;
    sprintf(req, "GET %s %s\n", room, name);
    if (send_text(fd, req) == -1 || file_recv_line(fd, line, sizeof(line)) == -1) {
        set_err(err, errlen, "서버와 통신하지 못했습니다");
        goto done;
    }
    if (check_reply(line, "OK ", err, errlen) == -1)
        goto done;
    if (file_parse_size(line + 3, &size) == -1 || size > FILE_SIZE_MAX) {
        set_err(err, errlen, "서버 응답이 올바르지 않습니다");
        goto done;
    }
    if ((out = open(dest_path, O_WRONLY | O_CREAT | O_EXCL, 0644)) == -1) {   /* 기존 파일을 덮어쓰지 않음 */
        set_err(err, errlen, "저장할 파일을 만들 수 없습니다 (같은 이름의 파일이 이미 있거나 폴더 권한 문제)");
        goto done;
    }
    for (left = size; left > 0; left -= want) {
        want = left < FILE_CHUNK ? left : FILE_CHUNK;
        if (file_recv_all(fd, buf, (size_t)want) == -1) {
            set_err(err, errlen, "수신 중 연결이 끊어졌습니다");
            goto done;
        }
        if (write(out, buf, (size_t)want) != want) {
            set_err(err, errlen, "파일에 쓸 수 없습니다 (저장 공간을 확인하세요)");
            goto done;
        }
    }
    ret = 0;
done:
    if (out != -1) {
        close(out);
        if (ret == -1)
            unlink(dest_path);                  /* 실패하면 불완전한 파일을 남기지 않음 */
    }
    close(fd);
    return ret;
}
