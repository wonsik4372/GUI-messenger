#ifndef CHAT_PROTOCOL_H
#define CHAT_PROTOCOL_H

#include <gio/gio.h>

enum { CHAT_DEFAULT_PORT = 3490, CHAT_WORD_MAX = 19,
       CHAT_TEXT_MAX = 480, CHAT_INCOMING_MAX = 4096 };

typedef struct {
    char data[CHAT_INCOMING_MAX + 1];
    gsize used;
} ChatFramer;

typedef gboolean (*ChatLineFunc)(const char *line, gpointer user_data);
typedef enum { CHAT_FEED_OK, CHAT_FEED_STOP, CHAT_FEED_INVALID } ChatFeedResult;

/* The callback receives a complete UTF-8 line, without LF or the optional CR.
 * FALSE stops processing when the callback ends the session. */
ChatFeedResult chat_framer_feed(ChatFramer *framer, const guint8 *bytes,
                                gsize length, ChatLineFunc callback,
                                gpointer user_data);
gboolean chat_parse_port(const char *text, guint16 *port);
gboolean chat_valid_word(const char *text);
const char *chat_text_error(const char *text);
gboolean chat_is_server_line(const char *line);
gboolean chat_is_registration_error(const char *line);
gboolean chat_is_room_error(const char *line);

#endif
