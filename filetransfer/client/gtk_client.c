#include <gtk/gtk.h>
#include <string.h>

#include "chat_client.h"
#include "file_panel.h"

enum { HISTORY_LINES = 1000 };

typedef struct {
    ChatClient *client;
    GtkWidget *window;
    GtkWidget *host, *port, *nickname, *connect, *disconnect;
    GtkWidget *status, *current_room, *feedback;
    GtkWidget *room_menu, *room, *composer, *input;
    GtkTextView *history;
} Ui;

static void scroll_to_end(GtkAdjustment *adjustment, gpointer data)
{
    (void)data;
    double page = gtk_adjustment_get_page_size(adjustment);
    if (page <= 0.0)
        return;
    double last = gtk_adjustment_get_upper(adjustment) - page;
    gtk_adjustment_set_value(adjustment, MAX(gtk_adjustment_get_lower(adjustment), last));
}

static void append(Ui *ui, const char *tag, const char *prefix, const char *message)
{
    GtkTextBuffer *buffer = gtk_text_view_get_buffer(ui->history);
    GtkTextIter pos;
    gtk_text_buffer_get_end_iter(buffer, &pos);
    gtk_text_buffer_insert_with_tags_by_name(buffer, &pos, prefix, -1, tag, NULL);
    gtk_text_buffer_insert(buffer, &pos, message, -1);
    gtk_text_buffer_insert(buffer, &pos, "\n", 1);
    int count = gtk_text_buffer_get_line_count(buffer);
    if (count > HISTORY_LINES + 1) {
        GtkTextIter first, keep;
        gtk_text_buffer_get_start_iter(buffer, &first);
        gtk_text_buffer_get_iter_at_line(buffer, &keep, count - HISTORY_LINES - 1);
        gtk_text_buffer_delete(buffer, &first, &keep);
    }
}

static gboolean has_focus(GtkWidget *widget, GtkWidget *focus)
{
    return focus && (focus == widget || gtk_widget_is_ancestor(focus, widget));
}

static void refresh(Ui *ui)
{
    ChatState state = chat_client_state(ui->client);
    gboolean offline = state == CHAT_OFFLINE;
    gboolean pending = chat_client_room_pending(ui->client);
    gboolean active = state == CHAT_READY && !pending;
    const char *status = "연결 안 됨";
    switch (state) {
    case CHAT_CONNECTING:  status = "서버에 접속 중…"; break;
    case CHAT_REGISTERING: status = "TCP 연결됨 · 닉네임 등록 중…"; break;
    case CHAT_READY:       status = pending ? "방 이동 응답 대기 중…" : "등록 완료"; break;
    case CHAT_CLOSING:     status = "연결 종료 중…"; break;
    case CHAT_OFFLINE:     break;
    }
    gtk_label_set_text(GTK_LABEL(ui->status), status);
    const char *room = chat_client_room(ui->client);
    g_autofree char *label = g_strdup_printf("현재 방: %s", room ? room : "—");
    gtk_label_set_text(GTK_LABEL(ui->current_room), label);

    GtkWindow *window = GTK_WINDOW(ui->window);
    GtkWidget *focus = gtk_window_get_focus(window);
    gboolean fields_focused = has_focus(ui->host, focus) || has_focus(ui->port, focus) ||
                             has_focus(ui->nickname, focus) || has_focus(ui->connect, focus);
    gboolean chat_focused = has_focus(ui->room_menu, focus) || has_focus(ui->composer, focus);
    gboolean can_disconnect = !offline && state != CHAT_CLOSING;
    if (offline && (chat_focused || has_focus(ui->disconnect, focus))) {
        gtk_widget_set_sensitive(ui->nickname, TRUE);
        gtk_window_set_focus(window, ui->nickname);
    } else if ((!offline && fields_focused) || (!active && chat_focused)) {
        gtk_widget_set_sensitive(ui->disconnect, can_disconnect);
        gtk_window_set_focus(window, can_disconnect ? ui->disconnect : NULL);
    } else if (!can_disconnect && has_focus(ui->disconnect, focus)) {
        gtk_window_set_focus(window, NULL);
    }

    gtk_widget_set_sensitive(ui->host, offline);
    gtk_widget_set_sensitive(ui->port, offline);
    gtk_widget_set_sensitive(ui->nickname, offline);
    gtk_widget_set_sensitive(ui->connect, offline);
    gtk_widget_set_sensitive(ui->disconnect, can_disconnect);
    gtk_button_set_label(GTK_BUTTON(ui->disconnect),
                         state == CHAT_CONNECTING || state == CHAT_REGISTERING ?
                         "취소" : "종료");
    gtk_widget_set_sensitive(ui->room_menu, active);
    gtk_widget_set_sensitive(ui->composer, active);
}

static void on_event(ChatClient *client, ChatEvent event, const char *text,
                     gpointer data)
{
    Ui *ui = data;
    (void)client;
    switch (event) {
    case CHAT_CHANGED: refresh(ui); return;
    case CHAT_SERVER:  append(ui, "server", "서버 │ ", text); return;
    case CHAT_PEER:    append(ui, "peer",   "상대 │ ", text); return;
    case CHAT_LOCAL:   append(ui, "self",   "나   │ ", text); return;
    case CHAT_CONNECT_ERROR:
        gtk_label_set_text(GTK_LABEL(ui->status), "접속 실패");
        break;
    case CHAT_REGISTRATION_ERROR:
        gtk_label_set_text(GTK_LABEL(ui->status), "등록 실패");
        break;
    case CHAT_CONNECTION_LOST:
        gtk_label_set_text(GTK_LABEL(ui->status), "연결 끊김");
        break;
    case CHAT_NOTICE: break;
    }
    gtk_label_set_text(GTK_LABEL(ui->feedback), text);
    if (event != CHAT_REGISTRATION_ERROR || !g_str_has_prefix(text, "[server] "))
        append(ui, "notice", "안내 │ ", text);
}

static const char *entry_value(GtkWidget *entry)
{
    return gtk_editable_get_text(GTK_EDITABLE(entry));
}

static void connect_clicked(GtkWidget *widget, gpointer data)
{
    Ui *ui = data;
    (void)widget;
    if (chat_client_state(ui->client) != CHAT_OFFLINE)
        return;
    guint16 port;
    gtk_label_set_text(GTK_LABEL(ui->feedback), "");
    if (!chat_parse_port(entry_value(ui->port), &port)) {
        on_event(ui->client, CHAT_NOTICE, "포트는 1~65535 사이의 숫자입니다.", ui);
        return;
    }
    if (chat_client_connect(ui->client, entry_value(ui->host), port,
                            entry_value(ui->nickname)))
        append(ui, "notice", "안내 │ ", "새 연결을 시작했습니다.");
}

static void disconnect_clicked(GtkButton *button, gpointer data)
{
    Ui *ui = data;
    (void)button;
    chat_client_disconnect(ui->client);
}

static void command_clicked(GtkWidget *widget, gpointer data)
{
    Ui *ui = data;
    ChatCommand cmd = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(widget), "command"));
    gtk_label_set_text(GTK_LABEL(ui->feedback), "");
    chat_client_command(ui->client, cmd, entry_value(ui->room));
}

static void send_message(Ui *ui)
{
    GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(ui->input));
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(buf, &start, &end);
    g_autofree char *message = gtk_text_buffer_get_text(buf, &start, &end, FALSE);
    gtk_label_set_text(GTK_LABEL(ui->feedback), "");
    if (chat_client_send(ui->client, message))
        gtk_text_buffer_set_text(buf, "", 0);
}

static void send_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    send_message(data);
}

static gboolean input_key(GtkEventControllerKey *controller, guint key,
                          guint keycode, GdkModifierType state, gpointer data)
{
    Ui *ui = data;
    (void)keycode;
    if (key != GDK_KEY_Return && key != GDK_KEY_KP_Enter)
        return FALSE;
    if (state & (GDK_SHIFT_MASK | GDK_CONTROL_MASK | GDK_ALT_MASK))
        return TRUE;
    GdkEvent *event = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(controller));
    if (event && gtk_text_view_im_context_filter_keypress(GTK_TEXT_VIEW(ui->input), event))
        return TRUE;
    send_message(ui);
    return TRUE;
}

/* A TextView preserves pasted line breaks so validation can reject the paste.
 * Reject it before insertion so the previous draft remains available. */
static void validate_insert(GtkTextBuffer *buffer, GtkTextIter *where,
                            const char *text, int length, gpointer data)
{
    Ui *ui = data;
    (void)where;
    if (length < 0)
        length = (int)strlen(text);
    if (memchr(text, '\n', (size_t)length) || memchr(text, '\r', (size_t)length) ||
        g_strstr_len(text, length, "\342\200\250") ||
        g_strstr_len(text, length, "\342\200\251")) {
        g_signal_stop_emission_by_name(buffer, "insert-text");
        on_event(ui->client, CHAT_NOTICE, "여러 줄을 붙여넣을 수 없습니다. 한 줄만 입력하세요.", ui);
    }
}

static gboolean close_window(GtkWindow *window, gpointer data)
{
    Ui *ui = data;
    (void)window;
    g_clear_pointer(&ui->client, chat_client_free);
    return FALSE;
}

static void destroy_ui(gpointer data)
{
    Ui *ui = data;
    g_clear_pointer(&ui->client, chat_client_free);
    g_free(ui);
}

static GtkWidget *make_entry(const char *label, const char *value, int width)
{
    GtkWidget *entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), label);
    gtk_editable_set_width_chars(GTK_EDITABLE(entry), width);
    if (value)
        gtk_editable_set_text(GTK_EDITABLE(entry), value);
    gtk_accessible_update_property(GTK_ACCESSIBLE(entry),
                                   GTK_ACCESSIBLE_PROPERTY_LABEL, label, -1);
    return entry;
}

static GtkWidget *make_button(GtkWidget *box, const char *name, GCallback callback,
                              Ui *ui)
{
    GtkWidget *button = gtk_button_new_with_label(name);
    gtk_box_append(GTK_BOX(box), button);
    g_signal_connect(button, "clicked", callback, ui);
    return button;
}

static void command_button(Ui *ui, const char *name, ChatCommand command)
{
    GtkWidget *button = make_button(ui->room_menu, name, G_CALLBACK(command_clicked), ui);
    g_object_set_data(G_OBJECT(button), "command", GINT_TO_POINTER(command));
}

static void activate(GtkApplication *app, gpointer data)
{
    (void)data;
    GtkWindow *existing = gtk_application_get_active_window(app);
    if (existing) {
        gtk_window_present(existing);
        return;
    }

    Ui *ui = g_new0(Ui, 1);
    ui->client = chat_client_new(on_event, ui);
    ui->window = gtk_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(ui->window), "팀 메신저 · GTK 4");
    gtk_window_set_default_size(GTK_WINDOW(ui->window), 800, 560);
    g_object_set_data_full(G_OBJECT(ui->window), "chat-ui", ui, destroy_ui);
    g_signal_connect(ui->window, "close-request", G_CALLBACK(close_window), ui);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(box, 16);
    gtk_widget_set_margin_end(box, 16);
    gtk_widget_set_margin_top(box, 16);
    gtk_widget_set_margin_bottom(box, 16);
    gtk_window_set_child(GTK_WINDOW(ui->window), box);

    GtkWidget *connection = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    ui->host = make_entry("서버 주소", "127.0.0.1", 14);
    ui->port = make_entry("포트", "3490", 5);
    ui->nickname = make_entry("닉네임", NULL, 12);
    gtk_entry_set_input_purpose(GTK_ENTRY(ui->port), GTK_INPUT_PURPOSE_DIGITS);
    gtk_box_append(GTK_BOX(box), connection);
    gtk_box_append(GTK_BOX(connection), gtk_label_new("서버"));
    gtk_box_append(GTK_BOX(connection), ui->host);
    gtk_box_append(GTK_BOX(connection), ui->port);
    gtk_box_append(GTK_BOX(connection), ui->nickname);
    ui->connect = make_button(connection, "접속", G_CALLBACK(connect_clicked), ui);
    gtk_widget_add_css_class(ui->connect, "suggested-action");
    ui->disconnect = make_button(connection, "종료", G_CALLBACK(disconnect_clicked), ui);
    g_signal_connect(ui->nickname, "activate", G_CALLBACK(connect_clicked), ui);

    GtkWidget *status_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    ui->status = gtk_label_new(NULL);
    ui->current_room = gtk_label_new(NULL);
    gtk_widget_add_css_class(ui->current_room, "heading");
    gtk_box_append(GTK_BOX(box), status_row);
    gtk_box_append(GTK_BOX(status_row), ui->status);
    gtk_box_append(GTK_BOX(status_row), ui->current_room);
    gtk_box_append(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));

    ui->room_menu = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append(GTK_BOX(box), ui->room_menu);
    ui->room = make_entry("방 이름", NULL, 12);
    gtk_box_append(GTK_BOX(ui->room_menu), ui->room);
    g_object_set_data(G_OBJECT(ui->room), "command", GINT_TO_POINTER(CHAT_JOIN));
    g_signal_connect(ui->room, "activate", G_CALLBACK(command_clicked), ui);
    command_button(ui, "입장", CHAT_JOIN);
    command_button(ui, "로비 복귀", CHAT_LEAVE);
    command_button(ui, "방 목록", CHAT_ROOMS);
    command_button(ui, "사용자 목록", CHAT_USERS);
    command_button(ui, "도움말", CHAT_HELP);

    gtk_box_append(GTK_BOX(box), file_panel_new(GTK_WINDOW(ui->window), &ui->client, ui->host));

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(scroll), TRUE);
    g_signal_connect(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroll)),
                     "changed", G_CALLBACK(scroll_to_end), NULL);
    ui->history = GTK_TEXT_VIEW(gtk_text_view_new());
    gtk_text_view_set_editable(ui->history, FALSE);
    gtk_text_view_set_cursor_visible(ui->history, FALSE);
    gtk_text_view_set_wrap_mode(ui->history, GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(ui->history, 10);
    gtk_text_view_set_right_margin(ui->history, 10);
    gtk_text_view_set_top_margin(ui->history, 8);
    gtk_text_view_set_bottom_margin(ui->history, 8);
    gtk_accessible_update_property(GTK_ACCESSIBLE(ui->history),
                                   GTK_ACCESSIBLE_PROPERTY_LABEL, "채팅 기록", -1);
    GtkTextBuffer *buffer = gtk_text_view_get_buffer(ui->history);
    gtk_text_buffer_create_tag(buffer, "self", "weight", PANGO_WEIGHT_BOLD, NULL);
    gtk_text_buffer_create_tag(buffer, "peer", "weight", PANGO_WEIGHT_SEMIBOLD, NULL);
    gtk_text_buffer_create_tag(buffer, "server", "style", PANGO_STYLE_ITALIC, NULL);
    gtk_text_buffer_create_tag(buffer, "notice", "weight", PANGO_WEIGHT_MEDIUM, NULL);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), GTK_WIDGET(ui->history));
    gtk_box_append(GTK_BOX(box), scroll);

    ui->feedback = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(ui->feedback), 0);
    gtk_label_set_wrap(GTK_LABEL(ui->feedback), TRUE);
    gtk_box_append(GTK_BOX(box), ui->feedback);
    ui->composer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append(GTK_BOX(box), ui->composer);
    gtk_box_append(GTK_BOX(ui->composer), gtk_label_new("메시지"));
    GtkWidget *input_scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(input_scroll),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(input_scroll), TRUE);
    gtk_widget_set_hexpand(input_scroll, TRUE);
    gtk_widget_set_size_request(input_scroll, -1, 48);
    ui->input = gtk_text_view_new();
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(ui->input), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(ui->input), 6);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(ui->input), 8);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(ui->input), 8);
    gtk_accessible_update_property(GTK_ACCESSIBLE(ui->input),
                                   GTK_ACCESSIBLE_PROPERTY_LABEL, "메시지 입력", -1);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(input_scroll), ui->input);
    gtk_box_append(GTK_BOX(ui->composer), input_scroll);
    GtkWidget *send = make_button(ui->composer, "보내기", G_CALLBACK(send_clicked), ui);
    gtk_widget_add_css_class(send, "suggested-action");

    g_signal_connect(gtk_text_view_get_buffer(GTK_TEXT_VIEW(ui->input)), "insert-text",
                     G_CALLBACK(validate_insert), ui);
    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(input_key), ui);
    gtk_widget_add_controller(ui->input, keys);

    refresh(ui);
    append(ui, "notice", "안내 │ ", "닉네임을 입력하고 접속하세요. 등록이 끝나면 채팅을 시작할 수 있습니다.");
    gtk_window_present(GTK_WINDOW(ui->window));
    gtk_widget_grab_focus(ui->nickname);
}

int main(int argc, char **argv)
{
    g_autoptr(GtkApplication) app =
        gtk_application_new("org.example.TeamMessenger", G_APPLICATION_NON_UNIQUE);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
