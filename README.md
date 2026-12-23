# GW-BASIC for x64 Windows

A native 64-bit port of the GW-BASIC source that Microsoft published (dated 1983), written in C17.
[DESIGN.md](DESIGN.md) explains the structure and the plan.

**Status: version 1.0.0, all five milestones are done.** The language, the full-screen editor, data files, graphics, sound, event trapping, printing and serial ports work. Machine code (`CALL`, `USR`) and hardware ports (`INP`, `OUT`) stop with `Advanced Feature`.

## Run

`gwbasic.exe` is one file. It needs no installation and no other files, only Windows 11 on x64.
It is not signed, so Windows may warn about it when it was downloaded from the internet.


`gwbasic.exe program.bas` loads and runs a program. Ctrl-C stops a program, `SYSTEM` leaves.
The screen is 80 x 25, so the window must be at least that large. What was in the terminal before comes back at the end.
Input or output can be redirected (`gwbasic.exe < session.txt`). There is no screen editor then: typed lines are echoed, and `INKEY$` reads the next character of the input.

| Option | Effect |
|---|---|
| `--lpt1=NAME` | Where `LPRINT` and `LLIST` go: a file, or a printer that takes plain text, such as `\\server\name`. Without it, `printer.txt` in the current folder. `--lpt2` and `--lpt3` are the same for `LPT2:` and `LPT3:` |
| `--com1=COM7` | The Windows port behind `COM1:`. `--com1=COM7,115200` fixes the speed, whatever the program asks for. A named pipe (`\\.\pipe\name`) works too, and `loop` returns what is sent. `--com2` is the same for `COM2:` |
| `--speed=pc` | Run about as fast as a PC of 1983, for games and delay loops. `--speed=500` means 500 statements a second |
| `--utf8` | Text programs and printed text are UTF-8 instead of code page 437. Data files are never converted |
| `--version`, `--license`, `--help` | Show it and end |

The options `/F:`, `/S:`, `/C:` and `/M:` of old batch files are accepted and have no effect.

## Build

Needs clang (LLVM-MinGW), `mingw32-make` and Python 3 on the PATH. This makes `build/gwbasic.exe`:

```powershell
mingw32-make
```
This makes `dist/gwbasic.exe`, the file to give away, and a zip with this README and the license:
```powershell
mingw32-make dist
```

## Editing

Move the cursor to any line on the screen, change it and press Enter: BASIC reads that line back from the screen.

| Key | Effect |
|---|---|
| Arrows, Home, End | Move; Ctrl-Left and Ctrl-Right go word by word |
| Ins | Insert on or off (block cursor); any cursor key turns it off |
| Del, Backspace, Ctrl-W | Delete a character, the one before, a word |
| Esc, Ctrl-End | Delete the line; delete to its end |
| Ctrl-Home, Ctrl-Z | Clear the screen; clear from the cursor down |
| Ctrl-Enter or Ctrl-J | Continue the line on the next screen line |
| F1 to F10 | The texts in the bottom line; `KEY 1,"text"` changes them, `KEY OFF` hides them, Ctrl-T shows and hides them |
| Alt + letter | A keyword, such as Alt-P for `PRINT` |
| Ctrl-S, Pause | Hold a listing or program until the next key |
| Ctrl-C, Ctrl-Break | Stop |

Windows Terminal keeps some keys for itself, such as Alt+Enter and Ctrl-Shift combinations.

## Graphics and sound

```basic
10 SCREEN 1:COLOR 1,0:KEY OFF
20 CIRCLE (160,100),60,2:PAINT (160,100),1,2
30 DRAW "C3 BM60,80 U20 R20 D20 L20":PLAY "T200 L16 C E G"
```

`SCREEN 1` has 320 x 200 points in four colors, `SCREEN 2` 640 x 200 in black and white; `SCREEN 0` goes back to text.
Windows Terminal 1.22 or later shows them as Sixel pictures, at the largest whole multiple of 320 x 200 that fits: a larger window or a smaller font changes the size.
A terminal without Sixel gets an approximation in colored half blocks, with the text still readable.

## Printer and serial ports

```basic
10 LPRINT "to printer.txt"
20 OPEN "COM1:9600,N,8,1,LF" AS 1:PRINT #1,"hello"
30 ON COM(1) GOSUB 100:COM(1) ON
40 GOTO 40
100 PRINT INPUT$(LOC(1),1);:RETURN
```

New text is added at the end of `printer.txt`. It is written after each line, and the file is closed at every `Ok`.
`INPUT #` and `LINE INPUT #` expect a line feed after each carriage return and wait for it. Programs that talk to devices without line feeds read with `INPUT$`.

## What works

- Tokenizer, `LIST`, `AUTO`, `RENUM`, `DELETE`, `TRON`
- All arithmetic in Microsoft's own number format, and all number printing, including `PRINT USING`
- Strings with the original garbage collection, arrays, `DEF FN`, `FOR`, `WHILE`, `GOSUB`, `ON`, `DATA`, `INPUT`
- `ON ERROR`, `RESUME`, `CONT`, `STOP`
- The screen: editor, `EDIT`, `LOCATE`, `COLOR`, `CLS`, `WIDTH 40` and `80`, `CSRLIN`, `POS`, `SCREEN(row,column)`
- The keyboard: `INKEY$`, `INPUT$`, `KEY`, Ctrl-Break
- Graphics: `SCREEN 1` and `2`, `COLOR`, `PSET`, `PRESET`, `LINE`, `CIRCLE`, `PAINT`, `DRAW`, `GET`, `PUT`, `POINT`
- Sound: `BEEP`, `SOUND`, `PLAY`, in the foreground or background
- Events: `ON KEY(n) GOSUB` with `KEY(n) ON`, `OFF` and `STOP`. `ON COM(n) GOSUB` works the same way. `PEN` and `STRIG` are accepted, but nothing sets them off.
- `BSAVE`, `BLOAD`; `PEEK` and `POKE` in BASIC's own memory, the text and graphics memory at `&HB800`, and a few BIOS bytes such as the timer and the key buffer
- `LOAD`, `SAVE` (tokenized, `,A` text, `,P` protected), `MERGE`, `RUN "file"`, `LIST ,"file"`
- Data files: `OPEN` (both forms), `CLOSE`, `RESET`, `PRINT #`, `WRITE #`, `INPUT #`, `LINE INPUT #`, `INPUT$(n,#f)`, `EOF`, `LOC`, `LOF`, `WIDTH #`; random files with `FIELD`, `LSET`, `RSET`, `GET`, `PUT`
- `CHAIN` (with `MERGE`, `ALL`, `DELETE`) and `COMMON`
- `FILES`, `KILL`, `NAME`; the devices `SCRN:`, `KYBD:` and `CONS:`
- The printers `LPT1:` to `LPT3:`: `LPRINT` (also `USING`), `LLIST`, `LPOS`, `WIDTH LPRINT`, `OPEN` with or without `BIN`
- The serial ports `COM1:` and `COM2:` with all options of `OPEN "COM1:..."`, `GET`, `PUT`, `EOF`, `LOC`, `LOF`
- `SAVE`, `LOAD`, `MERGE`, `LIST`, `BSAVE` and `BLOAD` also on these devices

## Differences from the original

- `USR`, `CALL`, `INP`, `OUT`, `WAIT` and `MOTOR` report `Advanced Feature`.
- There is no light pen and no joystick: `PEN`, `STICK` and `STRIG` return 0.
- Graphics text uses the 8 x 8 font that Windows has for MS-DOS programs.
- No sound when the output is redirected.
- Alt + letter while a program waits at `INPUT` does nothing. The original shows two stray characters.
- `TIMER`, `VIEW`, `WINDOW`, `SHELL` and other words of later versions are not in the 1983 source. `TIMER` is an ordinary variable there, so it is 0.
- `FRE` and `VARPTR` match a machine whose BASIC segment is laid out as in the test reference; a real PC of 1983 had different totals. `PEEK` outside the program and variable area does not show the original's work area.
- `PRINT USING` with a negated double zero (`-X#` where `X#` is 0) prints zero. The original source prints garbage.
- Programs are read and written whole. `SAVE` replaces the old file only after the new one is complete.
- File names can be long and contain folders. `FILES` lists the names as Windows stores them, without folders and hidden files; long names take more room. Up to 255 files can be open, as far as memory allows.
- Sequential files get their exact length: text, then one Ctrl-Z. The original wrote what was left in its buffer up to the next multiple of 128 bytes. Random files grow in steps of 128 bytes, as before.
- A file that is open cannot be deleted, renamed, or replaced by `SAVE`. The original misses this when `KILL` has a pattern.
- `NAME` can change only the case of a name. An empty file name is an error.
- Loading a tokenized program does not waste one byte of memory each time, so repeated `LOAD` and `SAVE` do not make the file grow.
- If `CHAIN MERGE ... ,DELETE` fails after it has deleted lines, `RESUME NEXT` goes on at an unpredictable place, and not at the same one as in the original.
- `LPOS(2)` and `LPOS(3)` give the column of the second and third printer. The original reads the wrong memory.
- `LOAD` and `MERGE` from a serial port take the whole program before they change anything. The original stores each line as it arrives.
- `GET` and `PUT` on a serial port with more characters than the record holds report `FIELD overflow`. The original writes past the buffer.
- Each serial port holds 255 characters for the program. More than that wait in Windows and are not lost as long as Windows has room.
- Three faults of the published screen code are not copied. Inserting beyond the end of a full line jumps into data (a crash). Text wrapping during `EDIT` can overwrite the line that is being shown. The check for room in the key buffer reads the wrong memory.
- Keys typed or pasted faster than a program reads them wait instead of getting lost.
- The published source leaves screen modes, colors and key codes to each PC maker. Those parts, and how points get to the screen, follow the IBM PC.
- Nested `GOSUB`s can go one level deeper or less deep before `Out of memory`.
- 1983 behavior that later versions changed is kept, for example `PRINT -"A"` is not an error.

## Tests

```powershell
mingw32-make test
```
compares the program with transcripts in `tests/golden`, writes and reads real files in a temporary folder, prints and talks to named pipes in place of serial ports, types at it on a real Windows console, and decodes the Sixel pictures it sends.
The transcripts come from `tests/ref`, a small interpreter that executes Microsoft's assembly source directly. With a clone of `microsoft/GW-BASIC` you can rerun the comparison:

| Command | Checks |
|---|---|
| `python -I tests/ref/compare.py <clone> build/gwbasic.exe tests/golden/tokens.in` | One session, line by line |
| `python -I tests/ref/fuzz.py <clone> build/gwbasic.exe 40 1` | Random programs: output and tokenized bytes (40 seconds, seed 1) |
| `python -I tests/ref/fuzz.py <clone> build/gwbasic.exe 40 1 files` | Random programs with data files and `CHAIN`: output and the files on disk |
| `python -I tests/ref/fuzz.py <clone> build/gwbasic.exe 40 1 ports` | Random programs that use printers and serial ports |
| `python -I tests/ref/edit.py <clone> build/edit_test.exe 40 1` | The editor: random keys, the whole screen compared before each key. Build it with `mingw32-make build/edit_test.exe` |
| `python -I tests/ref/edit.py <clone> build/edit_test.exe 40 1 graphics` | Random drawing and music: every point and note |
| `python -I tests/ref/edit.py <clone> build/edit_test.exe 40 1 events` | Random programs that trap keys |
| `python -I tests/ref/mathcmp.py <clone> math.dll` | Arithmetic routines; build `math.dll` from `tests/unit/math_dll.c`, `mbf.c` and `fmt.c` |

## License

MIT, see [LICENSE](LICENSE). The interpreter is derived from Microsoft's GW-BASIC source, Copyright (c) Microsoft Corporation. This is not a Microsoft product.
