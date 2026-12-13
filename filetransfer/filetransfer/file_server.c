/* file_server.c */
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "file_proto.h"

#define BACKLOG       10
#define MAX_CHILDREN  32            /* 동시에 처리할 최대 연결 수 */
#define MAX_LIST      200           /* 목록에 보낼 최대 파일 수 */
#define ROOT_MAX      400           /* 저장 폴더 경로 최대 길이 (경로 버퍼 넘침 방지) */

static const char *root = "./files";

static void send_err(int fd, const char *why)
{
    char msg[FILE_LINE_MAX];
    sprintf(msg, "ERR %s\n", why);
    file_send_all(fd, msg, strlen(msg));
}

/* 문자열 *p 에서 공백 앞까지를 떼어 내어 반환하고 *p 를 다음 위치로 옮김 */
static char *next_token(char **p)
{
    char *start = *p, *sp;
    if (start == NULL || *start == '\0')
        return NULL;
    sp = strchr(start, ' ');
    if (sp) {
        *sp = '\0';
        *p = sp + 1;
    } else {
        *p = start + strlen(start);
    }
    return start;
}

static void make_path(char *path, const char *room, const char *name)
{
    if (name)
        sprintf(path, "%s/%s/%s", root, room, name);
    else
        sprintf(path, "%s/%s", root, room);
}

static void do_upload(int fd, char *args)
{
    char *room = next_token(&args), *size_s = next_token(&args), *name = args;
    char path[1024], buf[FILE_CHUNK];
    int size, left, out;

    if (!room || !size_s || !name || !*name) {
        send_err(fd, "UPLOAD <방> <크기> <파일이름> 형식이 아닙니다");
        return;
    }
    if (!file_valid_room(room)) {
        send_err(fd, "방 이름이 올바르지 않습니다");
        return;
    }
    if (!file_valid_name(name)) {
        send_err(fd, "파일 이름이 올바르지 않습니다");
        return;
    }
    if (file_parse_size(size_s, &size) == -1 || size > FILE_SIZE_MAX) {
        send_err(fd, "파일 크기가 올바르지 않거나 10MB 를 넘습니다");
        return;
    }
    make_path(path, room, NULL);
    if (mkdir(path, 0755) == -1 && errno != EEXIST) {       /* 방 폴더가 없으면 생성 */
        send_err(fd, "방 폴더를 만들 수 없습니다");
        return;
    }
    make_path(path, room, name);
    /* O_EXCL: 같은 이름이 이미 있으면 덮어쓰지 않고 실패 */
    if ((out = open(path, O_WRONLY | O_CREAT | O_EXCL, 0644)) == -1) {
        send_err(fd, errno == EEXIST ? "같은 이름의 파일이 이미 있습니다"
                                     : "파일을 만들 수 없습니다");
        return;
    }
    file_send_all(fd, "READY\n", 6);

    for (left = size; left > 0; ) {
        int want = left < FILE_CHUNK ? left : FILE_CHUNK;
        if (file_recv_all(fd, buf, (size_t)want) == -1 || write(out, buf, (size_t)want) != want) {
            close(out);
            unlink(path);                       /* 중간에 끊기면 불완전한 파일을 지움 */
            printf("FILE: 업로드 실패, 삭제 %s\n", path);
            return;
        }
        left -= want;
    }
    close(out);
    file_send_all(fd, "OK\n", 3);
    printf("FILE: 업로드 %s (%d 바이트)\n", path, size);
}

static void do_list(int fd, char *args)
{
    char *room = next_token(&args);
    char path[1024], fpath[1300], line[FILE_LINE_MAX + 64];
    char names[MAX_LIST][FILE_NAME_MAX + 1];
    int sizes[MAX_LIST];
    struct dirent *pde;
    struct stat st;
    DIR *pdir;
    int n = 0, i;

    if (!room || !file_valid_room(room)) {
        send_err(fd, "방 이름이 올바르지 않습니다");
        return;
    }
    make_path(path, room, NULL);
    pdir = opendir(path);
    if (pdir != NULL) {
        while ((pde = readdir(pdir)) != NULL && n < MAX_LIST) {
            if (!file_valid_name(pde->d_name))          /* ".", "..", 숨김 파일 제외 */
                continue;
            sprintf(fpath, "%s/%s", path, pde->d_name);
            if (stat(fpath, &st) == -1 || !S_ISREG(st.st_mode) || st.st_size > FILE_SIZE_MAX)
                continue;
            strcpy(names[n], pde->d_name);
            sizes[n] = (int)st.st_size;
            n++;
        }
        closedir(pdir);
    }                                                   /* 폴더가 없으면 빈 목록 */
    sprintf(line, "OK %d\n", n);
    file_send_all(fd, line, strlen(line));
    for (i = 0; i < n; i++) {
        sprintf(line, "%d %s\n", sizes[i], names[i]);
        file_send_all(fd, line, strlen(line));
    }
}

static void do_get(int fd, char *args)
{
    char *room = next_token(&args), *name = args;
    char path[1024], buf[FILE_CHUNK], head[64];
    struct stat st;
    ssize_t r;
    int in;

    if (!room || !name || !*name || !file_valid_room(room) || !file_valid_name(name)) {
        send_err(fd, "방 또는 파일 이름이 올바르지 않습니다");
        return;
    }
    make_path(path, room, name);
    if ((in = open(path, O_RDONLY)) == -1) {
        send_err(fd, "그런 파일이 없습니다");
        return;
    }
    if (fstat(in, &st) == -1 || !S_ISREG(st.st_mode) || st.st_size > FILE_SIZE_MAX) {
        close(in);
        send_err(fd, "보낼 수 없는 파일입니다");
        return;
    }
    sprintf(head, "OK %d\n", (int)st.st_size);
    file_send_all(fd, head, strlen(head));
    while ((r = read(in, buf, sizeof(buf))) > 0)
        if (file_send_all(fd, buf, (size_t)r) == -1)
            break;
    close(in);
    printf("FILE: 다운로드 %s\n", path);
}

static void handle(int fd)
{
    char line[FILE_LINE_MAX], *args;

    if (file_recv_line(fd, line, sizeof(line)) == -1)
        return;
    args = strchr(line, ' ');
    if (args)
        *args++ = '\0';
    else
        args = line + strlen(line);
    if (strcmp(line, "UPLOAD") == 0)
        do_upload(fd, args);
    else if (strcmp(line, "LIST") == 0)
        do_list(fd, args);
    else if (strcmp(line, "GET") == 0)
        do_get(fd, args);
    else
        send_err(fd, "알 수 없는 명령입니다");
}

int main(int argc, char *argv[])
{
    int sockfd, new_fd, opt = 1, children = 0;
    int port = argc > 1 ? atoi(argv[1]) : FILE_PORT;
    struct sockaddr_in my_addr, their_addr;
    struct sigaction act;
    socklen_t sin_size;
    pid_t pid;

    if (argc > 2)
        root = argv[2];
    if (port <= 0 || port > 65535 || strlen(root) > ROOT_MAX) {
        fprintf(stderr, "usage: %s [port] [dir]\n", argv[0]);
        exit(1);
    }
    act.sa_handler = SIG_IGN;                           /* 끊어진 소켓에 써도 죽지 않게 함 */
    sigfillset(&(act.sa_mask));
    act.sa_flags = 0;
    sigaction(SIGPIPE, &act, NULL);

    if (mkdir(root, 0755) == -1 && errno != EEXIST) {
        perror("mkdir");
        exit(1);
    }
    if ((sockfd = socket(AF_INET, SOCK_STREAM, 0)) == -1) {
        perror("socket");
        exit(1);
    }
    setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    memset(&my_addr, 0, sizeof(my_addr));
    my_addr.sin_family = AF_INET;
    my_addr.sin_port = htons(port);
    my_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(sockfd, (struct sockaddr *)&my_addr, sizeof(my_addr)) == -1) {
        perror("bind");
        exit(1);
    }
    if (listen(sockfd, BACKLOG) == -1) {
        perror("listen");
        exit(1);
    }
    printf("File server up and running. (port %d, 저장 폴더 %s)\n", port, root);

    while (1) {
        sin_size = sizeof(their_addr);
        if ((new_fd = accept(sockfd, (struct sockaddr *)&their_addr, &sin_size)) == -1) {
            if (errno != EINTR)
                perror("accept");
            continue;
        }
        while (waitpid(-1, NULL, WNOHANG) > 0)          /* 종료된 자식 정리 */
            children--;
        if (children >= MAX_CHILDREN) {
            send_err(new_fd, "서버가 바쁩니다. 잠시 후 다시 시도하세요");
            close(new_fd);
            continue;
        }
        printf("FILE: 접속 %s\n", inet_ntoa(their_addr.sin_addr));
        pid = fork();
        if (pid == 0) {                                 /* 자식 프로세스 */
            close(sockfd);
            handle(new_fd);
            close(new_fd);
            exit(0);
        }
        if (pid > 0)
            children++;
        close(new_fd);                                  /* 부모는 이 소켓이 필요 없음 */
    }
}
