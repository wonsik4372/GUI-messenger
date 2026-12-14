CC          ?= cc
PKG_CONFIG  ?= pkg-config
CFLAGS      ?= -O2 -g
WARN        := -std=c11 -Wall -Wextra -Wpedantic
CORE        := chat_client.c chat_protocol.c
HEADERS     := chat_client.h chat_protocol.h

.PHONY: all clean test test-integration
all: messenger_client

messenger_client: gtk_client.c $(CORE) $(HEADERS) Makefile
	$(PKG_CONFIG) --exists gtk4 gio-2.0 || { echo 'GTK 4 개발 패키지(libgtk-4-dev)와 pkg-config를 설치하세요.' >&2; exit 1; }
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARN) $$($(PKG_CONFIG) --cflags gtk4 gio-2.0) $(LDFLAGS) -o $@ gtk_client.c $(CORE) $$($(PKG_CONFIG) --libs gtk4 gio-2.0) $(LDLIBS)

tests/test_chat: tests/test_chat.c $(CORE) $(HEADERS) Makefile
	$(PKG_CONFIG) --exists gio-2.0 || { echo 'libglib2.0-dev와 pkg-config를 설치하세요.' >&2; exit 1; }
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARN) -I. $$($(PKG_CONFIG) --cflags gio-2.0) $(LDFLAGS) -o $@ tests/test_chat.c $(CORE) $$($(PKG_CONFIG) --libs gio-2.0) $(LDLIBS)

test: tests/test_chat
	./tests/test_chat

test-integration: tests/test_chat
	./tests/test_chat --integration

clean:
	rm -f messenger_client tests/test_chat
