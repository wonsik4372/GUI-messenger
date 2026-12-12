#include "chat_client.h"

#include <string.h>

typedef struct {
    ChatEvent type;
    char *text;
} Record;

typedef struct {
    ChatClient *client;
    GPtrArray *records;
    gboolean saw_registering;
} Participant;

static void record_free(gpointer data)
{
    Record *record = data;
    g_free(record->text);
    g_free(record);
}

static void record_event(ChatClient *client, ChatEvent event, const char *text,
                         gpointer data)
{
    Participant *p = data;
    if (event == CHAT_CHANGED &&
        chat_client_state(client) == CHAT_REGISTERING)
        p->saw_registering = TRUE;
    Record *record = g_new(Record, 1);
    *record = (Record){ event, g_strdup(text) };
    g_ptr_array_add(p->records, record);
}

static void init_participant(Participant *p)
{
    p->records = g_ptr_array_new_with_free_func(record_free);
    p->client = chat_client_new(record_event, p);
}

static void free_participant(Participant *p)
{
    chat_client_free(p->client);
    g_ptr_array_unref(p->records);
}

static guint count_events(Participant *p, ChatEvent type, const char *match)
{
    guint count = 0;
    for (guint i = 0; i < p->records->len; i++) {
        Record *r = g_ptr_array_index(p->records, i);
        if (r->type == type && (!match || (r->text && strstr(r->text, match))))
            count++;
    }
    return count;
}

static void pump(void)
{
    while (g_main_context_iteration(NULL, FALSE))
        ;
    g_usleep(1000);
}

static void await_state(Participant *p, ChatState expected)
{
    const gint64 deadline = g_get_monotonic_time() + 4 * G_TIME_SPAN_SECOND;
    while (chat_client_state(p->client) != expected &&
           g_get_monotonic_time() < deadline)
        pump();
    g_assert_cmpint(chat_client_state(p->client), ==, expected);
}

static void await_event(Participant *p, ChatEvent type, const char *match)
{
    const gint64 deadline = g_get_monotonic_time() + 4 * G_TIME_SPAN_SECOND;
    while (!count_events(p, type, match) && g_get_monotonic_time() < deadline)
        pump();
    if (!count_events(p, type, match))
        g_error("Expected event %d containing %s", (int)type, match ? match : "(any)");
}

static void move_room(Participant *p, ChatCommand command, const char *target)
{
    g_autofree char *previous = g_strdup(chat_client_room(p->client));
    g_assert_true(chat_client_command(p->client, command, target));
    g_assert_true(chat_client_room_pending(p->client));
    g_assert_cmpstr(chat_client_room(p->client), ==, previous);
    const gint64 deadline = g_get_monotonic_time() + 4 * G_TIME_SPAN_SECOND;
    while (chat_client_room_pending(p->client) && g_get_monotonic_time() < deadline)
        pump();
    g_assert_false(chat_client_room_pending(p->client));
    g_assert_cmpint(chat_client_state(p->client), ==, CHAT_READY);
    g_assert_cmpstr(chat_client_room(p->client), ==, target ? target : "lobby");
}

static void dial(Participant *p, const char *nick)
{
    g_assert_true(chat_client_connect(p->client, "127.0.0.1", CHAT_DEFAULT_PORT, nick));
    g_assert_cmpint(chat_client_state(p->client), ==, CHAT_CONNECTING);
    g_assert_null(chat_client_room(p->client));
    g_assert_false(chat_client_send(p->client, "아직 보내지 않음"));
}

static void registered(Participant *p, const char *nick)
{
    dial(p, nick);
    await_state(p, CHAT_READY);
    g_assert_true(p->saw_registering);
    g_assert_cmpstr(chat_client_room(p->client), ==, "lobby");
}

static void test_integration(void)
{
    Participant a = {0}, b = {0}, c = {0}, duplicate = {0};
    init_participant(&a);
    init_participant(&b);
    init_participant(&c);
    init_participant(&duplicate);

    registered(&a, "검증A");
    registered(&b, "검증B");
    g_test_message("A and B: TCP connection, registration acknowledgement, lobby");

    dial(&duplicate, "검증A");
    await_event(&duplicate, CHAT_REGISTRATION_ERROR, "이미 사용중인 이름");
    g_assert_cmpint(chat_client_state(duplicate.client), ==, CHAT_OFFLINE);
    g_assert_null(chat_client_room(duplicate.client));
    g_assert_true(duplicate.saw_registering);
    g_test_message("Duplicate nickname: registration rejected, no room or chat permissions");

    move_room(&a, CHAT_JOIN, "같은방");
    move_room(&b, CHAT_JOIN, "같은방");
    registered(&c, "검증C");
    move_room(&c, CHAT_JOIN, "다른방");

    const char *from_a = "안녕하세요 B";
    const char *from_b = "반가워요 A";
    g_assert_true(chat_client_send(a.client, from_a));
    await_event(&b, CHAT_PEER, "[검증A] 안녕하세요 B");
    await_event(&a, CHAT_LOCAL, from_a);
    g_assert_true(chat_client_send(b.client, from_b));
    await_event(&a, CHAT_PEER, "[검증B] 반가워요 A");
    await_event(&b, CHAT_LOCAL, from_b);

    g_assert_true(chat_client_command(c.client, CHAT_USERS, NULL));
    await_event(&c, CHAT_SERVER, "[server] 다른방 방 사용자: 검증C");
    const gint64 observation = g_get_monotonic_time() + 250 * G_TIME_SPAN_MILLISECOND;
    while (g_get_monotonic_time() < observation)
        pump();
    g_assert_cmpuint(count_events(&a, CHAT_LOCAL, from_a), ==, 1);
    g_assert_cmpuint(count_events(&b, CHAT_LOCAL, from_b), ==, 1);
    g_assert_cmpuint(count_events(&a, CHAT_PEER, from_a), ==, 0);
    g_assert_cmpuint(count_events(&b, CHAT_PEER, from_b), ==, 0);
    g_assert_cmpuint(count_events(&c, CHAT_PEER, NULL), ==, 0);
    g_test_message("Two-way Korean chat, exactly one local echo, C isolated in another room");

    g_assert_true(chat_client_command(a.client, CHAT_ROOMS, NULL));
    await_event(&a, CHAT_SERVER, "[server] 채팅방 목록");
    await_event(&a, CHAT_SERVER, "  같은방 (2명)");
    await_event(&a, CHAT_SERVER, "  다른방 (1명)");
    g_assert_true(chat_client_command(a.client, CHAT_USERS, NULL));
    await_event(&a, CHAT_SERVER, "[server] 같은방 방 사용자: 검증A 검증B");
    move_room(&a, CHAT_JOIN, "같은방");
    await_event(&a, CHAT_SERVER, "이미 그 방에 있습니다");
    move_room(&a, CHAT_LEAVE, NULL);
    await_event(&a, CHAT_SERVER, "[server] lobby 방에 입장했습니다");
    g_test_message("Room list, user list, rejected same-room move, and acknowledged return to lobby");

    chat_client_disconnect(b.client);
    await_state(&b, CHAT_OFFLINE);
    g_assert_false(chat_client_send(b.client, "연결 종료 뒤에는 전송 안 함"));
    /* Detach a new attempt before it completes, then open the same client
     * again immediately. A stale callback must not affect the new attempt. */
    dial(&b, "취소확인");
    chat_client_disconnect(b.client);
    await_state(&b, CHAT_OFFLINE);
    registered(&b, "재접속B");
    g_assert_cmpuint(count_events(&b, CHAT_CONNECT_ERROR, NULL), ==, 0);
    g_assert_cmpuint(count_events(&b, CHAT_REGISTRATION_ERROR, NULL), ==, 0);
    g_test_message("Graceful disconnect, immediate cancellation, and re-registration on reconnect");

    chat_client_disconnect(a.client);
    chat_client_disconnect(b.client);
    chat_client_disconnect(c.client);
    await_state(&a, CHAT_OFFLINE);
    await_state(&b, CHAT_OFFLINE);
    await_state(&c, CHAT_OFFLINE);
    free_participant(&a);
    free_participant(&b);
    free_participant(&c);
    free_participant(&duplicate);
    for (int i = 0; i < 10; i++)
        pump();
}

static gboolean collect_line(const char *line, gpointer data)
{
    g_ptr_array_add(data, g_strdup(line));
    return TRUE;
}

static void test_framer(void)
{
    g_autoptr(GPtrArray) lines = g_ptr_array_new_with_free_func(g_free);
    ChatFramer state = {0};
    const char *chunks = "가\n[다] 한글\r\n공지";
    const guint8 *p = (const guint8 *)chunks;
    g_assert_cmpint(chat_framer_feed(&state, p, 1, collect_line, lines), ==,
                    CHAT_FEED_OK);
    g_assert_cmpuint(lines->len, ==, 0);
    g_assert_cmpint(chat_framer_feed(&state, p + 1, strlen(chunks) - 1,
                                    collect_line, lines), ==, CHAT_FEED_OK);
    g_assert_cmpuint(lines->len, ==, 2);
    g_assert_cmpstr(g_ptr_array_index(lines, 0), ==, "가");
    g_assert_cmpstr(g_ptr_array_index(lines, 1), ==, "[다] 한글");
    g_assert_cmpint(chat_framer_feed(&state, (const guint8 *)"\n", 1,
                                    collect_line, lines), ==, CHAT_FEED_OK);
    g_assert_cmpstr(g_ptr_array_index(lines, 2), ==, "공지");

    guint8 long_line[CHAT_INCOMING_MAX + 1];
    memset(long_line, 'a', sizeof long_line);
    g_assert_cmpint(chat_framer_feed(&state, long_line, sizeof long_line,
                                    collect_line, lines), ==, CHAT_FEED_INVALID);
    state = (ChatFramer){0};
    const guint8 bad_utf8[] = { 0xff, '\n' };
    g_assert_cmpint(chat_framer_feed(&state, bad_utf8, sizeof bad_utf8,
                                    collect_line, lines), ==, CHAT_FEED_INVALID);
}

static void test_input(void)
{
    guint16 port = 0;
    g_assert_true(chat_parse_port("3490", &port));
    g_assert_cmpuint(port, ==, 3490);
    g_assert_false(chat_parse_port("0", &port));
    g_assert_false(chat_parse_port("65536", &port));
    g_assert_false(chat_parse_port("3490x", &port));
    g_assert_true(chat_valid_word("가나다라마바1"));
    g_assert_false(chat_valid_word("가나다라마바사"));
    g_assert_false(chat_valid_word("두 단어"));
    g_assert_false(chat_valid_word("한\n줄"));
    g_assert_null(chat_text_error("한글 메시지"));
    g_assert_nonnull(chat_text_error(" "));
    g_assert_nonnull(chat_text_error("한\n줄"));
    g_assert_nonnull(chat_text_error("/quit"));
}

int main(int argc, char **argv)
{
    const gboolean integration = argc == 2 && g_str_equal(argv[1], "--integration");
    if (integration)
        argc = 1;
    g_test_init(&argc, &argv, NULL);
    if (integration)
        g_test_add_func("/chat/team-server", test_integration);
    else {
        g_test_add_func("/chat/framer", test_framer);
        g_test_add_func("/chat/input", test_input);
    }
    return g_test_run();
}
