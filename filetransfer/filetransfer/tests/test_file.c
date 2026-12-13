/* tests/test_file.c */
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
#include "../file_client.h"

static int pass, fail;
static int port = 3491;
static char err[256];

#define CHECK(cond, what) do { if (cond) { pass++; printf("PASS  %s\n", what); } \
    else { fail++; printf("FAIL  %s  (err=%s)\n", what, err); } } while (0)

static void make_file(const char *path, long long size, unsigned seed)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    unsigned char buf[7001];            /* 일부러 청크(4096)와 어긋나는 크기 */
    long long left = size;
    srand(seed);
    while (left > 0) {
        size_t n = left < (long long)sizeof(buf) ? (size_t)left : sizeof(buf);
        for (size_t i = 0; i < n; i++)
            buf[i] = (unsigned char)rand();     /* 0x00, '\n' 등 모든 바이트 값 포함 */
        if (write(fd, buf, n) != (ssize_t)n) { perror("write"); exit(1); }
        left -= (long long)n;
    }
    close(fd);
}

static int same_file(const char *a, const char *b)
{
    FILE *fa = fopen(a, "rb"), *fb = fopen(b, "rb");
    int ca, cb, ok = fa && fb;
    while (ok) {
        ca = fgetc(fa); cb = fgetc(fb);
        if (ca != cb) ok = 0;
        if (ca == EOF) break;
    }
    if (fa) fclose(fa);
    if (fb) fclose(fb);
    return ok;
}

static int raw_request(const char *text, char *reply, size_t max, int half_close)
{
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port) };
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    ssize_t n;
    inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    if (connect(fd, (struct sockaddr *)&a, sizeof(a)) == -1) return -1;
    send(fd, text, strlen(text), 0);
    if (half_close) shutdown(fd, SHUT_WR);
    n = recv(fd, reply, max - 1, 0);
    reply[n > 0 ? n : 0] = '\0';
    close(fd);
    return (int)n;
}


int main(int argc, char **argv)
{
    static fx_entry list[FX_MAX_LIST]; int n, i;
    char reply[512];
    const char *room = "testroom";

    if (argc > 1) port = atoi(argv[1]);
    if (system("rm -rf /tmp/ft_work && mkdir -p /tmp/ft_work") != 0) return 2;

    /* 1. 업로드: 작은 파일, 빈 파일, 큰 파일(2MB+), 한글 이름/공백 이름 */
    make_file("/tmp/ft_work/small.bin", 1234, 1);
    make_file("/tmp/ft_work/empty.bin", 0, 2);
    make_file("/tmp/ft_work/big.bin", 2 * 1024 * 1024 + 123, 3);
    make_file("/tmp/ft_work/한글 파일 이름.bin", 5000, 4);
    CHECK(fx_upload("127.0.0.1", port, room, "/tmp/ft_work/small.bin", err, sizeof(err)) == 0, "작은 파일 업로드");
    CHECK(fx_upload("127.0.0.1", port, room, "/tmp/ft_work/empty.bin", err, sizeof(err)) == 0, "빈 파일(0바이트) 업로드");
    CHECK(fx_upload("127.0.0.1", port, room, "/tmp/ft_work/big.bin", err, sizeof(err)) == 0, "2MB 파일 업로드");
    CHECK(fx_upload("127.0.0.1", port, room, "/tmp/ft_work/한글 파일 이름.bin", err, sizeof(err)) == 0, "한글/공백 이름 업로드");

    /* 2. 목록 */
    CHECK(fx_list("127.0.0.1", port, room, list, &n, err, sizeof(err)) == 0 && n == 4, "목록 4개");
    int found_big = 0, found_kr = 0;
    for (i = 0; i < n; i++) {
        if (!strcmp(list[i].name, "big.bin") && list[i].size == 2 * 1024 * 1024 + 123) found_big = 1;
        if (!strcmp(list[i].name, "한글 파일 이름.bin") && list[i].size == 5000) found_kr = 1;
    }
    CHECK(found_big && found_kr, "목록의 이름과 크기가 맞음");
    CHECK(fx_list("127.0.0.1", port, "emptyroom", list, &n, err, sizeof(err)) == 0 && n == 0, "파일 없는 방의 목록은 비어 있음");

    /* 3. 다운로드 + 바이트 단위 비교 */
    CHECK(fx_download("127.0.0.1", port, room, "big.bin", "/tmp/ft_work/big.down", err, sizeof(err)) == 0
          && same_file("/tmp/ft_work/big.bin", "/tmp/ft_work/big.down"), "2MB 파일 받기 - 원본과 동일");
    CHECK(fx_download("127.0.0.1", port, room, "한글 파일 이름.bin", "/tmp/ft_work/kr.down", err, sizeof(err)) == 0
          && same_file("/tmp/ft_work/한글 파일 이름.bin", "/tmp/ft_work/kr.down"), "한글/공백 이름 파일 받기 - 동일");
    CHECK(fx_download("127.0.0.1", port, room, "empty.bin", "/tmp/ft_work/empty.down", err, sizeof(err)) == 0
          && same_file("/tmp/ft_work/empty.bin", "/tmp/ft_work/empty.down"), "빈 파일 받기 - 동일");

    /* 4. 오류 처리 */
    CHECK(fx_upload("127.0.0.1", port, room, "/tmp/ft_work/small.bin", err, sizeof(err)) == -1
          && strstr(err, "이미 있습니다"), "같은 이름 업로드는 거부 (덮어쓰기 방지)");
    CHECK(fx_download("127.0.0.1", port, room, "none.txt", "/tmp/ft_work/none.down", err, sizeof(err)) == -1
          && access("/tmp/ft_work/none.down", F_OK) == -1, "없는 파일 받기는 실패하고 빈 파일을 남기지 않음");
    CHECK(fx_download("127.0.0.1", port, room, "../x", "/tmp/ft_work/x.down", err, sizeof(err)) == -1, "클라이언트 쪽 ../ 거부");
    CHECK(raw_request("GET testroom ../../../etc/passwd\n", reply, sizeof(reply), 0) > 0 && !strncmp(reply, "ERR", 3), "서버 쪽 경로 침입(../) 거부");
    CHECK(raw_request("GET ../../etc passwd\n", reply, sizeof(reply), 0) > 0 && !strncmp(reply, "ERR", 3), "방 이름 경로 침입 거부");
    CHECK(raw_request("GET testroom /etc/passwd\n", reply, sizeof(reply), 0) > 0 && !strncmp(reply, "ERR", 3), "절대 경로 거부");
    CHECK(raw_request("UPLOAD testroom 999999999999 huge.bin\n", reply, sizeof(reply), 0) > 0 && !strncmp(reply, "ERR", 3), "자릿수 초과 크기 선언 거부");
    CHECK(raw_request("UPLOAD testroom 10485761 over.bin\n", reply, sizeof(reply), 0) > 0 && !strncmp(reply, "ERR", 3), "10MB 초과 크기 선언 거부");
    CHECK(raw_request("UPLOAD testroom -5 neg.bin\n", reply, sizeof(reply), 0) > 0 && !strncmp(reply, "ERR", 3), "음수 크기 거부");
    CHECK(raw_request("DELETE testroom x\n", reply, sizeof(reply), 0) > 0 && !strncmp(reply, "ERR", 3), "알 수 없는 명령 거부");
    CHECK(raw_request("UPLOAD testroom 10\n", reply, sizeof(reply), 0) > 0 && !strncmp(reply, "ERR", 3), "형식이 틀린 UPLOAD 거부");

    /* 5. 업로드 도중 연결이 끊기면 서버가 불완전한 파일을 지움 */
    {
        struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port) };
        int fd = socket(AF_INET, SOCK_STREAM, 0);
        inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
        connect(fd, (struct sockaddr *)&a, sizeof(a));
        send(fd, "UPLOAD testroom 100000 partial.bin\n", 35, 0);
        recv(fd, reply, sizeof(reply), 0);                 /* READY */
        char junk[1000] = {0};
        send(fd, junk, sizeof(junk), 0);
        close(fd);                                         /* 100000 중 1000 만 보내고 끊음 */
        usleep(300000);
        CHECK(fx_list("127.0.0.1", port, room, list, &n, err, sizeof(err)) == 0 && n == 4, "끊긴 업로드의 잔여 파일이 목록에 없음");
            CHECK(fx_upload("127.0.0.1", port, room, "/tmp/ft_work/small.bin", err, sizeof(err)) == -1, "(참고) small.bin 은 여전히 중복 거부");
    }

    /* 6. 받을 위치에 같은 이름 파일이 있으면 덮어쓰지 않음 */
    CHECK(fx_download("127.0.0.1", port, room, "small.bin", "/tmp/ft_work/big.down", err, sizeof(err)) == -1
          && same_file("/tmp/ft_work/big.bin", "/tmp/ft_work/big.down"), "받을 위치에 같은 이름이 있으면 덮어쓰지 않음");

    /* 7. 서버 없음 */
    CHECK(fx_list("127.0.0.1", 1, room, list, &n, err, sizeof(err)) == -1 && strstr(err, "연결할 수 없습니다"), "서버가 없으면 이해할 수 있는 오류를 돌려줌");
    CHECK(fx_list("not-an-ip", port, room, list, &n, err, sizeof(err)) == -1, "IPv4 가 아닌 주소 거부");

    printf("\n== %d PASS / %d FAIL ==\n", pass, fail);
    return fail != 0;
}
