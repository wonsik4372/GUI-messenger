/* file_panel.c */
#include "file_panel.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/stat.h>

#include "file_client.h"

#define DOWNLOAD_DIR "downloads"          /* 받은 파일을 저장하는 폴더 (실행한 폴더 아래) */

static GtkWindow *main_window;
static ChatClient **chat;
static GtkWidget *host_field;
static GtkWidget *port_field;
static GtkWidget *status_label;
static GtkWidget *scrolled;               /* 목록 상자를 담는 스크롤 창 */

static fx_entry entries[FX_MAX_LIST];     /* 마지막으로 받은 파일 목록 */
static int entry_count;
static char selected[FILE_NAME_MAX + 1];  /* 목록에서 선택한 파일 이름 ("" 이면 선택 없음) */
static char msg[1024];                    /* 상태 줄에 쓸 문장 */

static void set_status(const char *text)
{
    gtk_label_set_text(GTK_LABEL(status_label), text);
}

/* 채팅 서버에 접속해서 방에 들어간 상태인지 확인하고 방 이름을 돌려줌. 아니면 NULL */
static const char *current_room(void)
{
    ChatClient *c = *chat;
    const char *room;

    if (c == NULL || chat_client_state(c) != CHAT_READY || chat_client_room_pending(c)) {
        set_status("먼저 채팅 서버에 접속하고 방에 입장하세요.");
        return NULL;
    }
    room = chat_client_room(c);
    if (room == NULL || room[0] == '\0') {
        set_status("먼저 방에 입장하세요.");
        return NULL;
    }
    return room;
}

/* 서버 주소와 포트 입력칸을 읽음. 올바르지 않으면 -1 */
static int read_server(const char **host, int *port)
{
    *host = gtk_editable_get_text(GTK_EDITABLE(host_field));
    *port = atoi(gtk_editable_get_text(GTK_EDITABLE(port_field)));
    if (*port < 1 || *port > 65535) {
        set_status("파일 서버 포트는 1~65535 사이의 숫자입니다.");
        return -1;
    }
    return 0;
}

/* ---------- 목록 ---------- */

static void on_row_selected(GtkListBox *box, GtkListBoxRow *row, gpointer data)
{
    int i;

    (void)box;
    (void)data;
    selected[0] = '\0';
    if (row == NULL)
        return;
    GtkWidget *label = gtk_list_box_row_get_child(row);                 
    strcpy(selected, gtk_label_get_text(GTK_LABEL(label)));
    for (i = 0; i < entry_count; i++) {
        if (strcmp(entries[i].name, selected) == 0) {
            sprintf(msg, "선택: %.200s (%d 바이트) - '받기'를 누르세요.", selected, entries[i].size);
            set_status(msg);
        }
    }
}

/* 목록 상자를 새로 만들어 스크롤 창에 끼움 (기존 상자는 교체됨) */
static void show_entries(void)
{
    GtkWidget *listbox = gtk_list_box_new();                             
    int i;

    gtk_list_box_set_selection_mode(GTK_LIST_BOX(listbox), GTK_SELECTION_SINGLE);
    g_signal_connect(listbox, "row-selected", G_CALLBACK(on_row_selected), NULL);
    selected[0] = '\0';
    for (i = 0; i < entry_count; i++)
        gtk_list_box_append(GTK_LIST_BOX(listbox), gtk_label_new(entries[i].name));
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), listbox);
}

static void do_list(void)
{
    char err[FX_ERR_MAX];
    const char *host, *room = current_room();
    int port;

    if (room == NULL || read_server(&host, &port) == -1)
        return;
    if (fx_list(host, port, room, entries, &entry_count, err, sizeof(err)) == -1) {
        sprintf(msg, "목록 확인 실패: %s", err);
        set_status(msg);
        return;
    }
    show_entries();
    if (entry_count == 0)
        set_status("이 방에는 아직 올라온 파일이 없습니다.");
    else {
        sprintf(msg, "파일 %d개. 받을 파일을 선택하세요.", entry_count);
        set_status(msg);
    }
}

static void on_list_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    (void)data;
    do_list();
}

/* ---------- 보내기 ---------- */

static void on_file_open_finish(GObject *src_object, GAsyncResult *res, gpointer data)
{
    GtkFileDialog *dialog = GTK_FILE_DIALOG(src_object);
    GError *error = NULL;
    GFile *file = gtk_file_dialog_open_finish(dialog, res, &error);
    char err[FX_ERR_MAX];
    const char *host, *room, *name, *slash;
    int port;

    (void)data;
    if (file == NULL) {
        set_status("파일 선택이 취소되었습니다.");
        if (!g_error_matches(error, GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_DISMISSED))
            g_printerr("파일 열기 오류: %s\n", error->message);
        g_clear_error(&error);
        return;
    }
    char *path = g_file_get_path(file);                                  
    g_object_unref(file);
    if (path == NULL) {
        set_status("선택한 파일의 경로를 알 수 없습니다.");
        return;
    }
    if ((room = current_room()) != NULL && read_server(&host, &port) == 0) {
        name = path;
        while ((slash = strchr(name, '/')) != NULL)
            name = slash + 1;
        if (fx_upload(host, port, room, path, err, sizeof(err)) == -1) {
            sprintf(msg, "보내기 실패: %s", err);
            set_status(msg);
        } else {
            sprintf(msg, "보냈습니다: %.200s", name);
            set_status(msg);
            /* 같은 방 사람들에게 알림: 평범한 채팅 한 줄이므로 채팅 서버는 수정할 필요가 없음 */
            sprintf(msg, "[파일] %.200s 을 올렸습니다. '목록 보기'에서 받을 수 있어요.", name);
            chat_client_send(*chat, msg);
            do_list();
        }
    }
    g_free(path);
}

static void on_send_clicked(GtkButton *button, gpointer data)
{
    GtkFileDialog *dialog;

    (void)button;
    (void)data;
    if (current_room() == NULL)
        return;
    dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "보낼 파일 선택");
    gtk_file_dialog_open(dialog, main_window, NULL, on_file_open_finish, NULL);
    g_object_unref(dialog);
}

/* ---------- 받기 ---------- */

static void on_receive_clicked(GtkButton *button, gpointer data)
{
    char err[FX_ERR_MAX], dest[FILE_NAME_MAX + 32];
    const char *host, *room = current_room();
    int port;

    (void)button;
    (void)data;
    if (room == NULL || read_server(&host, &port) == -1)
        return;
    if (selected[0] == '\0') {
        set_status("목록에서 받을 파일을 먼저 선택하세요.");
        return;
    }
    if (mkdir(DOWNLOAD_DIR, 0755) == -1 && errno != EEXIST) {           
        set_status("저장 폴더(downloads)를 만들 수 없습니다.");
        return;
    }
    sprintf(dest, "%s/%s", DOWNLOAD_DIR, selected);
    if (fx_download(host, port, room, selected, dest, err, sizeof(err)) == -1) {
        sprintf(msg, "받기 실패: %s", err);
        set_status(msg);
        return;
    }
    sprintf(msg, "받았습니다: %s", dest);
    set_status(msg);
}

/* ---------- 패널 만들기 ---------- */

GtkWidget *file_panel_new(GtkWindow *window, ChatClient **client, GtkWidget *host_entry)
{
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    GtkWidget *send_button = gtk_button_new_with_label("파일 보내기");
    GtkWidget *list_button = gtk_button_new_with_label("목록 보기");
    GtkWidget *receive_button = gtk_button_new_with_label("받기");

    main_window = window;
    chat = client;
    host_field = host_entry;

    port_field = gtk_entry_new();                                        
    gtk_editable_set_text(GTK_EDITABLE(port_field), "3491");
    status_label = gtk_label_new("파일: 접속 후 방에 입장하면 사용할 수 있습니다.");
    gtk_widget_set_hexpand(status_label, TRUE);

    scrolled = gtk_scrolled_window_new();
    gtk_widget_set_hexpand(scrolled, TRUE);
    gtk_widget_set_vexpand(scrolled, TRUE);
    show_entries();                                                      /* 빈 목록 */

    g_signal_connect(send_button, "clicked", G_CALLBACK(on_send_clicked), NULL);
    g_signal_connect(list_button, "clicked", G_CALLBACK(on_list_clicked), NULL);
    g_signal_connect(receive_button, "clicked", G_CALLBACK(on_receive_clicked), NULL);

    gtk_box_append(GTK_BOX(hbox), gtk_label_new("파일 포트:"));
    gtk_box_append(GTK_BOX(hbox), port_field);
    gtk_box_append(GTK_BOX(hbox), send_button);
    gtk_box_append(GTK_BOX(hbox), list_button);
    gtk_box_append(GTK_BOX(hbox), receive_button);
    gtk_box_append(GTK_BOX(vbox), hbox);
    gtk_box_append(GTK_BOX(vbox), scrolled);
    gtk_box_append(GTK_BOX(vbox), status_label);
    return vbox;
}
