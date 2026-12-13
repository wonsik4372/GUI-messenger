/* file_proto.h */
#ifndef FILE_PROTO_H
#define FILE_PROTO_H

#include <stddef.h>

#define FILE_PORT       3491
#define FILE_ROOM_MAX   19                      /* 채팅 서버의 방 이름 제한과 같음 */
#define FILE_NAME_MAX   200                     /* 파일 이름 최대 바이트 */
#define FILE_SIZE_MAX   (10 * 1024 * 1024)      /* 파일 하나당 최대 10MB */
#define FILE_LINE_MAX   512                     /* 제어 줄 최대 길이 */
#define FILE_CHUNK      4096                    /* 한 번에 읽고 쓰는 크기 */

int file_send_all(int fd, const void *buf, size_t n);   /* 0 성공, -1 실패 */
int file_recv_all(int fd, void *buf, size_t n);         /* 정확히 n 바이트, 0 성공 */
int file_recv_line(int fd, char *line, size_t max);     /* '\n' 까지, 길이 반환 / -1 */
int file_valid_room(const char *room);                  /* 1 = 사용 가능 */
int file_valid_name(const char *name);
int file_parse_size(const char *s, int *out);           /* 숫자만 9자리 이하, 0 성공 */

#endif
