CC = gcc
CFLAGS = -Wall -Wextra -O2 -std=c11

all: wwvbd

wwvbd: wwvbd.c
	$(CC) $(CFLAGS) -o $@ $<

clean:
	rm -f wwvbd

.PHONY: all clean
