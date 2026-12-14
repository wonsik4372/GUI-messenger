#include "chat_client.h"

#include <string.h>

enum { WRITE_QUEUE_MAX = 32, READ_CHUNK = 1024,
       RESPONSE_TIMEOUT = 10, QUIT_TIMEOUT = 2 };

typedef struct {
    char *wire;
    char *local_text;
    gboolean quit;
} Outgoing;

typedef struct Session {
    guint refs;
    ChatClient *owner; /* Cleared before cancellation or disposal. */
    ChatState state;
    GSocketConnection *connection;
    GCancellable *cancel;
    GQueue waiting;
    Outgoing *writing;
    guint timer;
    ChatFramer framer;
    char *nickname;
    char *room;
    char *pending_room;
} Session;

struct ChatClient {
    Session *session;
    ChatEventFunc callback;
    gpointer user_data;
};

static void emit(ChatClient *client, ChatEvent event, const char *text)
{
    if (client->callback)
        client->callback(client, event, text, client->user_data);
}

static void outgoing_free(gpointer pointer)
{
    Outgoing *item = pointer;
    g_free(item->wire);
    g_free(item->local_text);
    g_free(item);
}

static Session *session_ref(Session *s)
{
    s->refs++;
    return s;
}

static void session_unref(gpointer pointer)
{
    Session *s = pointer;
    if (--s->refs)
        return;
    g_queue_clear_full(&s->waiting, outgoing_free);
    g_clear_object(&s->connection);
    g_object_unref(s->cancel);
    g_free(s->nickname);
    g_free(s->room);
    g_free(s->pending_room);
    g_free(s);
}

static void stop_timer(Session *s)
{
    if (s->timer) {
        guint id = s->timer;
        s->timer = 0;
        g_source_remove(id);
    }
}

static void detach(ChatClient *client)
{
    Session *s = client->session;
    if (!s)
        return;
    client->session = NULL;
    s->owner = NULL;
    stop_timer(s);
    g_cancellable_cancel(s->cancel);
    if (s->connection)
        g_socket_close(g_socket_connection_get_socket(s->connection), NULL);
    g_queue_clear_full(&s->waiting, outgoing_free);
    /* The write callback owns its buffer until write_all_finish, even on cancel. */
    session_unref(s);
}

static void finish(Session *s, ChatEvent event, const char *text)
{
    ChatClient *client = s->owner;
    if (client) {
        detach(client);
        emit(client, CHAT_CHANGED, NULL);
        emit(client, event, text);
    }
}

static void set_state(Session *s, ChatState state)
{
    s->state = state;
    emit(s->owner, CHAT_CHANGED, NULL);
}

static gboolean timed_out(gpointer data)
{
    Session *s = data;
    s->timer = 0;
    switch (s->state) {
    case CHAT_CONNECTING:
        finish(s, CHAT_CONNECT_ERROR, "서버 접속 시간이 초과되었습니다.");
        break;
    case CHAT_REGISTERING:
        finish(s, CHAT_REGISTRATION_ERROR, "서버의 닉네임 등록 응답을 받지 못했습니다.");
        break;
    case CHAT_CLOSING:
        finish(s, CHAT_NOTICE, "종료 응답을 기다리지 않고 연결을 닫았습니다.");
        break;
    case CHAT_READY:
        finish(s, CHAT_CONNECTION_LOST,
               "방 이동 응답을 확인할 수 없어 연결을 닫았습니다. 다시 접속하세요.");
        break;
    case CHAT_OFFLINE:
        break;
    }
    return G_SOURCE_REMOVE;
}

static void start_timer(Session *s, guint seconds)
{
    stop_timer(s);
    s->timer = g_timeout_add_seconds_full(G_PRIORITY_DEFAULT, seconds, timed_out,
                                         session_ref(s), session_unref);
}

static void io_error(Session *s, const char *action, const GError *error)
{
    g_autofree char *message = g_strdup_printf("%s: %s", action, error->message);
    ChatEvent event = CHAT_CONNECTION_LOST;
    if (s->state == CHAT_CONNECTING)
        event = CHAT_CONNECT_ERROR;
    else if (s->state == CHAT_REGISTERING)
        event = CHAT_REGISTRATION_ERROR;
    finish(s, event, message);
}

static void write_next(Session *s);

static void on_write(GObject *source, GAsyncResult *result, gpointer data)
{
    Session *s = data;
    Outgoing *sent = s->writing;
    s->writing = NULL;
    g_autoptr(GError) error = NULL;
    gsize written;
    gboolean ok = g_output_stream_write_all_finish(G_OUTPUT_STREAM(source),
                                                    result, &written, &error);
    if (s->owner) {
        if (!ok)
            io_error(s, "송신 실패", error);
        else if (sent->quit)
            finish(s, CHAT_NOTICE, "연결을 종료했습니다.");
        else {
            if (sent->local_text)
                emit(s->owner, CHAT_LOCAL, sent->local_text);
            write_next(s);
        }
    }
    outgoing_free(sent);
    session_unref(s);
}

static void write_next(Session *s)
{
    if (s->writing || g_queue_is_empty(&s->waiting))
        return;
    s->writing = g_queue_pop_head(&s->waiting);
    GOutputStream *out = g_io_stream_get_output_stream(G_IO_STREAM(s->connection));
    g_output_stream_write_all_async(out, s->writing->wire, strlen(s->writing->wire),
                                    G_PRIORITY_DEFAULT, s->cancel,
                                    on_write, session_ref(s));
}

static gboolean enqueue(Session *s, const char *line,
                        const char *local_text, gboolean quit)
{
    if (!quit && g_queue_get_length(&s->waiting) >= WRITE_QUEUE_MAX) {
        emit(s->owner, CHAT_NOTICE, "송신 대기열이 가득 찼습니다. 잠시 뒤 다시 보내세요.");
        return FALSE;
    }
    Outgoing *item = g_new0(Outgoing, 1);
    item->wire = g_strconcat(line, "\n", NULL);
    item->local_text = g_strdup(local_text);
    item->quit = quit;
    g_queue_push_tail(&s->waiting, item);
    write_next(s);
    return TRUE;
}

static gboolean handle_line(const char *line, gpointer data)
{
    Session *s = data;
    if (*line)
        emit(s->owner, chat_is_server_line(line) ? CHAT_SERVER : CHAT_PEER, line);

    if (s->state == CHAT_REGISTERING) {
        g_autofree char *expected =
            g_strdup_printf("[server] %s 님 등록 완료 (현재 방: lobby)", s->nickname);
        if (g_str_equal(line, expected)) {
            stop_timer(s);
            s->room = g_strdup("lobby");
            set_state(s, CHAT_READY);
        } else if (chat_is_registration_error(line)) {
            finish(s, CHAT_REGISTRATION_ERROR, line);
        }
    } else if (s->state == CHAT_READY && s->pending_room) {
        g_autofree char *expected =
            g_strdup_printf("[server] %s 방에 입장했습니다", s->pending_room);
        if (g_str_equal(line, expected)) {
            stop_timer(s);
            g_free(s->room);
            s->room = g_steal_pointer(&s->pending_room);
            emit(s->owner, CHAT_CHANGED, NULL);
        } else if (chat_is_room_error(line)) {
            stop_timer(s);
            g_clear_pointer(&s->pending_room, g_free);
            emit(s->owner, CHAT_CHANGED, NULL);
        }
    }
    return s->owner != NULL;
}

static void read_next(Session *s);

static void on_read(GObject *source, GAsyncResult *result, gpointer data)
{
    Session *s = data;
    g_autoptr(GError) error = NULL;
    g_autoptr(GBytes) chunk = g_input_stream_read_bytes_finish(G_INPUT_STREAM(source),
                                                              result, &error);
    if (s->owner) {
        gsize size;
        if (!chunk) {
            io_error(s, "수신 실패", error);
        } else if (g_bytes_get_size(chunk) == 0) {
            if (s->state == CHAT_CLOSING)
                finish(s, CHAT_NOTICE, "연결을 종료했습니다.");
            else if (s->state == CHAT_REGISTERING)
                finish(s, CHAT_REGISTRATION_ERROR, "등록 전에 서버가 연결을 종료했습니다.");
            else
                finish(s, CHAT_CONNECTION_LOST, "서버가 연결을 종료했습니다.");
        } else {
            const guint8 *bytes = g_bytes_get_data(chunk, &size);
            ChatFeedResult feed = chat_framer_feed(&s->framer, bytes, size,
                                                   handle_line, s);
            if (feed == CHAT_FEED_INVALID)
                finish(s, s->state == CHAT_REGISTERING ?
                       CHAT_REGISTRATION_ERROR : CHAT_CONNECTION_LOST,
                       "서버에서 길이 제한을 넘거나 올바르지 않은 UTF-8 데이터를 받았습니다.");
            else if (feed == CHAT_FEED_OK)
                read_next(s);
        }
    }
    session_unref(s);
}

static void read_next(Session *s)
{
    GInputStream *in = g_io_stream_get_input_stream(G_IO_STREAM(s->connection));
    g_input_stream_read_bytes_async(in, READ_CHUNK, G_PRIORITY_DEFAULT, s->cancel,
                                    on_read, session_ref(s));
}

static void on_connect(GObject *source, GAsyncResult *result, gpointer data)
{
    Session *s = data;
    g_autoptr(GError) error = NULL;
    g_autoptr(GSocketConnection) connection =
        g_socket_client_connect_finish(G_SOCKET_CLIENT(source), result, &error);
    if (s->owner) {
        if (!connection) {
            io_error(s, "서버에 접속하지 못했습니다", error);
        } else {
            s->connection = g_steal_pointer(&connection);
            set_state(s, CHAT_REGISTERING);
            start_timer(s, RESPONSE_TIMEOUT);
            g_autofree char *registration = g_strconcat("/name ", s->nickname, NULL);
            enqueue(s, registration, NULL, FALSE);
            read_next(s);
        }
    }
    session_unref(s);
}

ChatClient *chat_client_new(ChatEventFunc callback, gpointer user_data)
{
    ChatClient *client = g_new0(ChatClient, 1);
    client->callback = callback;
    client->user_data = user_data;
    return client;
}

void chat_client_free(ChatClient *client)
{
    detach(client);
    g_free(client);
}

ChatState chat_client_state(const ChatClient *client)
{
    return client->session ? client->session->state : CHAT_OFFLINE;
}

const char *chat_client_room(const ChatClient *client)
{
    return client->session ? client->session->room : NULL;
}

gboolean chat_client_room_pending(const ChatClient *client)
{
    return client->session && client->session->pending_room;
}

gboolean chat_client_connect(ChatClient *client, const char *host,
                             guint16 port, const char *nickname)
{
    if (client->session)
        return FALSE;
    if (!host || !*host || strpbrk(host, " \r\n\t/") || !port) {
        emit(client, CHAT_NOTICE, "서버 주소와 포트(1~65535)를 확인하세요.");
        return FALSE;
    }
    if (!chat_valid_word(nickname)) {
        emit(client, CHAT_NOTICE, "닉네임은 공백 없이 UTF-8 기준 1~19바이트로 입력하세요.");
        return FALSE;
    }
    Session *s = g_new0(Session, 1);
    s->refs = 1;
    s->owner = client;
    s->nickname = g_strdup(nickname);
    s->cancel = g_cancellable_new();
    g_queue_init(&s->waiting);
    client->session = s;
    set_state(s, CHAT_CONNECTING);
    start_timer(s, RESPONSE_TIMEOUT);

    g_autoptr(GSocketClient) connector = g_socket_client_new();
    g_socket_client_set_enable_proxy(connector, FALSE);
    g_autoptr(GSocketConnectable) address = g_network_address_new(host, port);
    g_socket_client_connect_async(connector, address, s->cancel, on_connect,
                                  session_ref(s));
    return TRUE;
}

void chat_client_disconnect(ChatClient *client)
{
    Session *s = client->session;
    if (!s || s->state == CHAT_CLOSING)
        return;
    if (s->state != CHAT_READY) {
        finish(s, CHAT_NOTICE, "접속을 취소했습니다.");
        return;
    }
    set_state(s, CHAT_CLOSING);
    start_timer(s, QUIT_TIMEOUT);
    enqueue(s, "/quit", NULL, TRUE);
}

static gboolean ready_to_send(ChatClient *client)
{
    if (chat_client_state(client) != CHAT_READY) {
        emit(client, CHAT_NOTICE, "등록이 완료된 뒤에 사용할 수 있습니다.");
        return FALSE;
    }
    if (chat_client_room_pending(client)) {
        emit(client, CHAT_NOTICE, "방 이동 응답을 기다리고 있습니다.");
        return FALSE;
    }
    return TRUE;
}

gboolean chat_client_send(ChatClient *client, const char *message)
{
    if (!ready_to_send(client))
        return FALSE;
    const char *invalid = chat_text_error(message);
    if (invalid) {
        emit(client, CHAT_NOTICE, invalid);
        return FALSE;
    }
    return enqueue(client->session, message, message, FALSE);
}

gboolean chat_client_command(ChatClient *client, ChatCommand command,
                             const char *room)
{
    if (!ready_to_send(client))
        return FALSE;
    Session *s = client->session;
    g_autofree char *join = NULL;
    const char *line;
    const char *target = NULL;
    switch (command) {
    case CHAT_JOIN:
        if (!chat_valid_word(room)) {
            emit(client, CHAT_NOTICE, "방 이름은 공백 없이 UTF-8 기준 1~19바이트로 입력하세요.");
            return FALSE;
        }
        join = g_strconcat("/join ", room, NULL);
        line = join;
        target = room;
        break;
    case CHAT_LEAVE:
        line = "/leave";
        target = "lobby";
        break;
    case CHAT_ROOMS: line = "/rooms"; break;
    case CHAT_USERS: line = "/users"; break;
    case CHAT_HELP: line = "/help"; break;
    default: return FALSE;
    }
    if (!enqueue(s, line, NULL, FALSE))
        return FALSE;
    if (target) {
        s->pending_room = g_strdup(target);
        start_timer(s, RESPONSE_TIMEOUT);
        emit(client, CHAT_CHANGED, NULL);
    }
    return TRUE;
}
