# mingw32-make            build/gwbasic.exe
# mingw32-make test       transcripts, files, console, pictures (needs Python)
# mingw32-make dist       dist/gwbasic.exe, the file to give away, and a zip with README and LICENSE
# mingw32-make build/edit_test.exe   the editor without a console, for tests/ref/edit.py
CC      = clang
CFLAGS  = -std=c17 -O2 -g -Wall -Wextra
# Expressions nest on the C stack; BASIC's own stack limit is reached long before 64 MB.
LDFLAGS = -municode -Wl,--stack,67108864 -static
SRC     = $(wildcard src/core/*.c) $(wildcard src/hal/*.c)
OBJ     = $(patsubst src/%.c,build/%.o,$(SRC))

build/gwbasic.exe: $(OBJ) build/gwbasic.res.o
	$(CC) $(LDFLAGS) -o $@ $^ -lgdi32 -lwinmm
build/gwbasic.res.o: res/gwbasic.rc res/gwbasic.ico res/gwbasic.manifest LICENSE
	@python -c "import os; os.makedirs('build', exist_ok=True)"
	llvm-windres $< -o $@
dist: build/gwbasic.exe
	python -I res/pack.py
build/%.o: src/%.c src/core/gw.h src/core/screen.h src/core/words.h src/hal/hal.h src/hal/win.h
	@python -c "import os; os.makedirs(r'$(dir $@)', exist_ok=True)"
	$(CC) $(CFLAGS) -municode -c $< -o $@
test: build/gwbasic.exe build/sixel_test.exe
	python -I tests/run.py
	python -I tests/files.py
	python -I tests/ports.py
	python -I tests/console.py
	python -I tests/sixel.py
build/edit_test.exe: tests/unit/hal_test.c $(filter build/core/%,$(OBJ))
	$(CC) $(CFLAGS) -Wl,--stack,67108864 -static -o $@ $^
build/sixel_test.exe: tests/unit/sixel_test.c src/hal/win_console.c src/hal/win.h src/hal/hal.h
	$(CC) $(CFLAGS) -static -o $@ $< -lgdi32
.PHONY: test dist
