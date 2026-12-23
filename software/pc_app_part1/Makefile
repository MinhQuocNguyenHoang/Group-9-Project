CC       = gcc
WINDRES  = windres
CFLAGS   = -std=c11 -finput-charset=UTF-8 -Wall -Wextra -O2 -Isrc -Ithird_party/include
DB_LIBS  = -Lthird_party/lib -lsqlite3 -lwinhttp
GUI_LIBS = -mwindows -lgdi32 -lcomctl32 -ladvapi32 -lshell32 $(DB_LIBS)
CLI_LIBS = -ladvapi32 $(DB_LIBS)

COMMON_SRCS = src/protocol.c src/serial_port.c src/logger.c src/database.c src/cloud_sync.c
GUI_SRCS    = src/gui_main.c src/uart_client.c src/db_window.c $(COMMON_SRCS)
CLI_SRCS    = src/main.c $(COMMON_SRCS)

RES_OBJ     = app_res.o
GUI_TARGET  = pc_app.exe
CLI_TARGET  = pc_app_cli.exe

.PHONY: all clean test

all: $(GUI_TARGET) $(CLI_TARGET)

$(RES_OBJ): src/app.rc src/app.manifest src/app.ico
	$(WINDRES) src/app.rc -O coff -o $(RES_OBJ)

$(GUI_TARGET): $(GUI_SRCS) $(RES_OBJ) src/uart_client.h src/db_window.h src/database.h src/cloud_sync.h src/protocol.h src/serial_port.h src/logger.h
	$(CC) $(CFLAGS) $(GUI_SRCS) $(RES_OBJ) -o $(GUI_TARGET) $(GUI_LIBS)

$(CLI_TARGET): $(CLI_SRCS) src/database.h src/cloud_sync.h src/protocol.h src/serial_port.h src/logger.h
	$(CC) $(CFLAGS) $(CLI_SRCS) -o $(CLI_TARGET) $(CLI_LIBS)

test: $(CLI_TARGET)
	./$(CLI_TARGET) --selftest

clean:
	del /f /q $(GUI_TARGET) $(CLI_TARGET) $(RES_OBJ) 2>nul || true
