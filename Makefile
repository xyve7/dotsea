CC = gcc 
CFLAGS = -g -Wall -Wextra -Werror -O2 -std=gnu2x -fsanitize=address -Isrc/include -march=native 
CFILES = $(shell find src -type f -name '*.c')
COBJS = $(CFILES:.c=.o)

OUT = dotsea

.PHONY: all clean

$(OUT): $(COBJS)
	$(CC) $(CFLAGS) $(COBJS) -o bin/$(OUT) 
	
%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(COBJS) $(OUT)
