#ifndef CHAT_CLIENT_H
#define CHAT_CLIENT_H

#include "chat_protocol.h"

typedef struct ChatClient ChatClient;

typedef enum {
    CHAT_OFFLINE, CHAT_CONNECTING, CHAT_REGISTERING, CHAT_READY, CHAT_CLOSING
} ChatState;

typedef enum {
    CHAT_CHANGED, CHAT_NOTICE, CHAT_SERVER, CHAT_PEER, CHAT_LOCAL,
    CHAT_CONNECT_ERROR, CHAT_REGISTRATION_ERROR, CHAT_CONNECTION_LOST
} ChatEvent;

typedef enum {
    CHAT_JOIN, CHAT_LEAVE, CHAT_ROOMS, CHAT_USERS, CHAT_HELP
} ChatCommand;

/* Use on the default GLib main loop. Event strings are borrowed during the
 * callback. Callbacks may query state but must not mutate or free the client. */
typedef void (*ChatEventFunc)(ChatClient *client, ChatEvent event,
                              const char *text, gpointer user_data);

ChatClient *chat_client_new(ChatEventFunc callback, gpointer user_data);
void chat_client_free(ChatClient *client);
ChatState chat_client_state(const ChatClient *client);
const char *chat_client_room(const ChatClient *client);
gboolean chat_client_room_pending(const ChatClient *client);
gboolean chat_client_connect(ChatClient *client, const char *host,
                             guint16 port, const char *nickname);
void chat_client_disconnect(ChatClient *client);
gboolean chat_client_send(ChatClient *client, const char *message);
gboolean chat_client_command(ChatClient *client, ChatCommand command,
                             const char *room);

#endif
