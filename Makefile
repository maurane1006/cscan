CC = gcc
CFLAGS = -Wall -Wextra -Werror -O2 -pthread

cscan: src/main.c
	$(CC) $(CFLAGS) -o $@ $<

clean:
	rm -f cscan

.PHONY: clean
