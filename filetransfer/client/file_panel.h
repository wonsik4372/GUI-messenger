/* file_panel.h */
#ifndef FILE_PANEL_H
#define FILE_PANEL_H

#include <gtk/gtk.h>
#include "chat_client.h"

GtkWidget *file_panel_new(GtkWindow *window, ChatClient **client, GtkWidget *host_entry);

#endif
