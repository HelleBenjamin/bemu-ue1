cc := gcc
cflags = -O2 -Wall -Wextra

all:
	$(cc) $(cflags) -o bemu-ue1 bemu-ue1.c

install:
	sudo cp bemu-ue1 /usr/local/bin