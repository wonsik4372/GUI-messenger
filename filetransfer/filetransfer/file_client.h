/* file_client.h */
#ifndef FILE_CLIENT_H
#define FILE_CLIENT_H

#include <stddef.h>
#include "file_proto.h"

#define FX_MAX_LIST 200             /* 서버가 보내는 목록 최대 개수 */
#define FX_ERR_MAX  256             /* err 버퍼 권장 크기 */

typedef struct {
    char name[FILE_NAME_MAX + 1];
    int size;
} fx_entry;

int fx_upload(const char *host, int port, const char *room, const char *path,
              char *err, size_t errlen);
/* list 는 호출한 쪽이 FX_MAX_LIST 개 이상의 크기로 준비. 받은 개수는 *count */
int fx_list(const char *host, int port, const char *room,
            fx_entry *list, int *count, char *err, size_t errlen);
int fx_download(const char *host, int port, const char *room, const char *name,
                const char *dest_path, char *err, size_t errlen);

#endif
