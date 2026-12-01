CC = gcc
CFLAGS = -std=c11 -Wall -Wextra -g -Iinclude -D_POSIX_C_SOURCE=200809L
LDFLAGS = -lws2_32

SRC = $(wildcard src/StorageEngine/*.c)
OBJ = $(patsubst src/%.c, build/%.o, $(SRC))
TARGET = bin/storageEngine.exe

all: $(TARGET)

$(TARGET): $(OBJ)
	@if not exist bin mkdir bin
	$(CC) $(OBJ) -o $(TARGET) $(LDFLAGS)

build/%.o: src/%.c
	@if not exist "$(dir $@)" mkdir "$(dir $@)"
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	@if exist build rmdir /s /q build
	@if exist bin rmdir /s /q bin

.PHONY: all clean