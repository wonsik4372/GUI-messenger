#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <unistd.h>

#define PORT 3490
#define QLEN 10
#define MAX_USER 30
#define BUF_SIZE 512

struct user {
    int fd;
    char name[20];
    char room[20];
};

struct user users[MAX_USER];

void send_msg(int fd, char *msg)
{
    send(fd, msg, strlen(msg), 0);
}

int find_fd(int fd)
{
    int i;
    for (i = 0; i < MAX_USER; i++)
        if (users[i].fd == fd)
            return i;
    return -1;
}

int find_name(char *name)
{
    int i;
    for (i = 0; i < MAX_USER; i++)
        if (users[i].fd != -1 && strcmp(users[i].name, name) == 0)
            return i;
    return -1;
}

void send_room(char *room, char *msg, int except)
{
    int i;
    for (i = 0; i < MAX_USER; i++) {
        if (users[i].fd == -1 || users[i].name[0] == '\0')
            continue;
        if (strcmp(users[i].room, room) == 0 && users[i].fd != except)
            send_msg(users[i].fd, msg);
    }
}

int check_word(char *s)
{
    if (strlen(s) == 0 || strlen(s) >= 20)
        return 0;
    if (strchr(s, ' ') != NULL)
        return 0;
    return 1;
}

void room_list(int fd)
{
    int i, j, cnt, dup;
    char msg[BUF_SIZE];

    send_msg(fd, "[server] 채팅방 목록\n");
    for (i = 0; i < MAX_USER; i++) {
        if (users[i].fd == -1 || users[i].name[0] == '\0')
            continue;
        dup = 0;
        for (j = 0; j < i; j++)
            if (users[j].fd != -1 && users[j].name[0] != '\0' && strcmp(users[j].room, users[i].room) == 0)
                dup = 1;
        if (dup)
            continue;
        cnt = 0;
        for (j = i; j < MAX_USER; j++)
            if (users[j].fd != -1 && users[j].name[0] != '\0' && strcmp(users[j].room, users[i].room) == 0)
                cnt++;
        sprintf(msg, "  %s (%d명)\n", users[i].room, cnt);
        send_msg(fd, msg);
    }
}

void user_list(int fd, char *room)
{
    int i;
    char msg[BUF_SIZE];

    sprintf(msg, "[server] %s 방 사용자:", room);
    for (i = 0; i < MAX_USER; i++) {
        if (users[i].fd != -1 && users[i].name[0] != '\0' && strcmp(users[i].room, room) == 0) {
            strcat(msg, " ");
            strcat(msg, users[i].name);
        }
    }
    strcat(msg, "\n");
    send_msg(fd, msg);
}

void do_command(int k, char *line)
{
    char msg[BUF_SIZE + 64];
    int fd = users[k].fd;

    if (strncmp(line, "/name ", 6) == 0) {
        if (users[k].name[0] != '\0') {
            send_msg(fd, "[server] 이미 등록되어 있습니다\n");
        }
        else if (!check_word(line + 6)) {
            send_msg(fd, "[server] 이름은 공백 없이 19자 이하로 해주세요\n");
        }
        else if (find_name(line + 6) != -1) {
            send_msg(fd, "[server] 이미 사용중인 이름입니다\n");
        }
        else {
            strcpy(users[k].name, line + 6);
            strcpy(users[k].room, "lobby");
            sprintf(msg, "[server] %s 님 등록 완료 (현재 방: lobby)\n", users[k].name);
            send_msg(fd, msg);
            sprintf(msg, "*** %s 님이 들어왔습니다 ***\n", users[k].name);
            send_room("lobby", msg, fd);
            printf("SERVER: fd=%d 사용자 등록 %s\n", fd, users[k].name);
        }
    }
    else if (users[k].name[0] == '\0') {
        send_msg(fd, "[server] 먼저 /name 이름 으로 등록하세요\n");
    }
    else if (strcmp(line, "/rooms") == 0) {
        room_list(fd);
    }
    else if (strcmp(line, "/users") == 0) {
        user_list(fd, users[k].room);
    }
    else if (strncmp(line, "/join ", 6) == 0 || strcmp(line, "/leave") == 0) {
        char room[20];
        if (line[1] == 'l')
            strcpy(room, "lobby");
        else if (!check_word(line + 6)) {
            send_msg(fd, "[server] 방 이름은 공백 없이 19자 이하로 해주세요\n");
            return;
        }
        else
            strcpy(room, line + 6);
        if (strcmp(room, users[k].room) == 0) {
            send_msg(fd, "[server] 이미 그 방에 있습니다\n");
            return;
        }
        sprintf(msg, "*** %s 님이 나갔습니다 ***\n", users[k].name);
        send_room(users[k].room, msg, fd);
        strcpy(users[k].room, room);
        sprintf(msg, "*** %s 님이 들어왔습니다 ***\n", users[k].name);
        send_room(room, msg, fd);
        sprintf(msg, "[server] %s 방에 입장했습니다\n", room);
        send_msg(fd, msg);
        printf("SERVER: %s -> %s 방\n", users[k].name, room);
    }
    else if (strcmp(line, "/help") == 0) {
        send_msg(fd, "[server] /rooms /join 방이름 /leave /users /quit\n");
    }
    else if (line[0] == '/') {
        send_msg(fd, "[server] 없는 명령입니다 (/help)\n");
    }
    else {
        sprintf(msg, "[%s] %s\n", users[k].name, line);
        send_room(users[k].room, msg, fd);
        printf("SERVER: (%s) %s", users[k].room, msg);
    }
}

void remove_user(int k)
{
    char msg[BUF_SIZE];

    if (users[k].name[0] != '\0') {
        sprintf(msg, "*** %s 님이 나갔습니다 ***\n", users[k].name);
        send_room(users[k].room, msg, users[k].fd);
    }
    printf("SERVER: 접속 종료 (fd=%d %s)\n", users[k].fd, users[k].name);
    close(users[k].fd);
    users[k].fd = -1;
    users[k].name[0] = '\0';
    users[k].room[0] = '\0';
}

int main(int argc, char *argv[])
{
    struct sockaddr_in server_addr;
    int sockfd, new_fd;
    struct sockaddr_in cad;
    socklen_t alen;
    fd_set readfds, activefds;
    int i, k, maxfd = 0, numbytes;
    char buf[BUF_SIZE];
    char *line;

    for (i = 0; i < MAX_USER; i++) {
        users[i].fd = -1;
        users[i].name[0] = '\0';
    }

    if ((sockfd = socket(AF_INET, SOCK_STREAM, 0)) < 0) {
        perror("socket() failed");
        exit(1);
    }
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(PORT);
    server_addr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(sockfd, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        perror("bind() failed");
        exit(1);
    }
    if (listen(sockfd, QLEN) < 0) {
        fprintf(stderr, "listen failed\n");
        exit(1);
    }

    FD_ZERO(&activefds);
    FD_SET(sockfd, &activefds);
    maxfd = sockfd;

    printf("Chat server up and running. (port %d)\n", PORT);
    while (1) {
        readfds = activefds;
        if (select(maxfd + 1, &readfds, NULL, NULL, NULL) < 0) {
            perror("select");
            exit(EXIT_FAILURE);
        }
        for (i = 0; i <= maxfd; ++i) {
            if (!FD_ISSET(i, &readfds))
                continue;
            if (i == sockfd) {
                alen = sizeof(cad);
                if ((new_fd = accept(sockfd, (struct sockaddr *)&cad, &alen)) < 0) {
                    fprintf(stderr, "accept failed\n");
                    continue;
                }
                k = find_fd(-1);
                if (k == -1) {
                    send_msg(new_fd, "[server] 사용자가 가득 찼습니다\n");
                    close(new_fd);
                    continue;
                }
                users[k].fd = new_fd;
                FD_SET(new_fd, &activefds);
                if (new_fd > maxfd)
                    maxfd = new_fd;
                printf("SERVER: 접속 %s (fd=%d)\n", inet_ntoa(cad.sin_addr), new_fd);
                send_msg(new_fd, "[server] /name 이름 으로 사용자 등록을 해주세요\n");
            }
            else {
                k = find_fd(i);
                numbytes = recv(i, buf, sizeof(buf) - 1, 0);
                if (numbytes <= 0) {
                    remove_user(k);
                    FD_CLR(i, &activefds);
                    continue;
                }
                buf[numbytes] = '\0';
                line = strtok(buf, "\r\n");
                while (line != NULL) {
                    if (strcmp(line, "/quit") == 0) {
                        remove_user(k);
                        FD_CLR(i, &activefds);
                        break;
                    }
                    do_command(k, line);
                    line = strtok(NULL, "\r\n");
                }
            }
        }
    }
    close(sockfd);
}
