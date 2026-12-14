#include "chat_protocol.h"

#include <string.h>

ChatFeedResult chat_framer_feed(ChatFramer *framer, const guint8 *bytes,
                                gsize length, ChatLineFunc callback,
                                gpointer user_data)
{
    for (gsize i = 0; i < length; i++) {
        if (bytes[i] != '\n') {
            if (framer->used == CHAT_INCOMING_MAX || bytes[i] == '\0')
                return CHAT_FEED_INVALID;
            framer->data[framer->used++] = (char)bytes[i];
            continue;
        }
        gsize n = framer->used;
        framer->used = 0;
        if (n > 0 && framer->data[n - 1] == '\r')
            n--;
        framer->data[n] = '\0';
        if (!g_utf8_validate(framer->data, (gssize)n, NULL))
            return CHAT_FEED_INVALID;
        if (!callback(framer->data, user_data))
            return CHAT_FEED_STOP;
    }
    return CHAT_FEED_OK;
}

gboolean chat_parse_port(const char *text, guint16 *port)
{
    char *end = NULL;
    if (!text || !*text || strspn(text, "0123456789") != strlen(text))
        return FALSE;
    guint64 value = g_ascii_strtoull(text, &end, 10);
    if (*end || value == 0 || value > G_MAXUINT16)
        return FALSE;
    *port = (guint16)value;
    return TRUE;
}

gboolean chat_valid_word(const char *text)
{
    if (!text || !*text || strlen(text) > CHAT_WORD_MAX ||
        !g_utf8_validate(text, -1, NULL))
        return FALSE;
    for (const char *p = text; *p; p = g_utf8_next_char(p)) {
        gunichar ch = g_utf8_get_char(p);
        if (g_unichar_isspace(ch) || g_unichar_iscntrl(ch))
            return FALSE;
    }
    return TRUE;
}

const char *chat_text_error(const char *text)
{
    if (!text || !*text)
        return "메시지를 입력하세요.";
    if (strlen(text) > CHAT_TEXT_MAX)
        return "메시지는 UTF-8 기준 최대 480바이트입니다.";
    if (!g_utf8_validate(text, -1, NULL))
        return "올바른 UTF-8 메시지를 입력하세요.";
    gboolean has_content = FALSE;
    for (const char *p = text; *p; p = g_utf8_next_char(p)) {
        gunichar ch = g_utf8_get_char(p);
        if (ch == '\r' || ch == '\n' || ch == 0x2028 || ch == 0x2029)
            return "한 줄씩 보내세요. 여러 줄 메시지는 전송하지 않습니다.";
        if (g_unichar_iscntrl(ch))
            return "메시지에 제어 문자를 넣을 수 없습니다.";
        if (!g_unichar_isspace(ch))
            has_content = TRUE;
    }
    if (!has_content)
        return "빈 메시지는 보낼 수 없습니다.";
    if (*text == '/')
        return "슬래시로 시작하는 명령은 방 메뉴 버튼으로 실행하세요.";
    return NULL;
}

gboolean chat_is_server_line(const char *line)
{
    return g_str_has_prefix(line, "[server] ") ||
           g_str_has_prefix(line, "*** ") ||
           g_str_has_prefix(line, "  ");
}

gboolean chat_is_registration_error(const char *line)
{
    return g_str_equal(line, "[server] 이미 사용중인 이름입니다") ||
           g_str_equal(line, "[server] 이름은 공백 없이 19자 이하로 해주세요") ||
           g_str_equal(line, "[server] 이미 등록되어 있습니다") ||
           g_str_equal(line, "[server] 사용자가 가득 찼습니다");
}

gboolean chat_is_room_error(const char *line)
{
    return g_str_equal(line, "[server] 이미 그 방에 있습니다") ||
           g_str_equal(line, "[server] 방 이름은 공백 없이 19자 이하로 해주세요");
}
