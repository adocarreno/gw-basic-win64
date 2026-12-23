# GW-BASIC for Windows 11 Terminal (x64): analysis and design

Status: all five milestones are done (see section 8).
Source analyzed: `microsoft/GW-BASIC`, commit `edf82c2`. The code itself is dated 10 Feb 1983. MIT license.

## 1. Summary

**Recommendation:** rewrite the interpreter in C17 as a native x64 console program, working module by module from the 1983 assembly. Keep its data formats and its 64 KB memory model exactly. Replace the missing hardware layer with a Windows one.

- **It cannot be recompiled.** The source is 16-bit 8086 assembly, and x64 Windows does not run 16-bit code.
- **It is incomplete.** 63 hardware routines are called but not included. PC makers supplied their own.
- **That gap helps us.** The missing routines mark a clean boundary, and Windows Terminal can sit behind it.
- **The hard part is fidelity**, not size: floating-point format, number printing, the full-screen editor, and tokenized files.

## 2. What is in the repo

About 35,000 lines, no build scripts, no binaries.

| Area | Files | Role |
|---|---|---|
| Core | `GWMAIN`, `GWEVAL`, `GWLIST`, `GWDATA`, `NEXT86` | Tokenizer, statement loop, expressions, LIST, errors |
| Keywords | `IBMRES` | IBM-compatible token tables and dispatch |
| Data | `BIPTRG`, `BISTRS`, `BIMISC`, `BIPRTU`, `FIVEO` | Variables, strings, garbage collection, PRINT USING, WHILE, CHAIN |
| Math | `MATH1`, `MATH2` | Software floating point, formatting, SIN/LOG/EXP/RND |
| Screen | `SCNDRV`, `SCNEDT` | Full-screen editor, wrapping, scrolling |
| Devices | `GIO86`, `GIODSK`, `GIOKYB`, `GIOSCN`, `GIOCOM`, `GIOLPT`, `GIOCON`, `DSKCOM` | One 15-operation interface per device |
| Graphics and events | `GENGRP`, `ADVGRP`, `MACLNG`, `GWSTS` | LINE, CIRCLE, PAINT, DRAW, PLAY, ON KEY/COM/PEN |
| Startup | `GWINIT`, `ITSA86`, `GWRAM` | Memory map, command-line switches |

### Findings that shape the design

1. **Direct DOS calls are few and confined to six files** (`INT 21h` in `GIODSK`, `GIO86`, `GIOCON`, `GWSTS`, `GWINIT`, `ITSA86`), so they are easy to replace. Disk access uses CP/M-style file control blocks: 8.3 names and no directories.
2. **This is not GW-BASIC 3.23.** The later features were switched off (`GWLEV2=0`):
   - `SHELL`, `TIMER`, `CHDIR`, `MKDIR`, `RMDIR`, `ENVIRON`, `VIEW`, `WINDOW`, `PMAP`, `ERDEV` and `IOCTL` all jump to one stub that raises error 73, "Advanced Feature".
   - Except for `IOCTL`, they are also missing from the keyword table, so the tokenizer does not recognize them.
   - `PALETTE` is likewise not recognized, and its stub raises "Syntax error".
3. **Everything lives in one 64 KB data segment** (`GWINIT`): program, then variables, arrays, free space, strings and stack. `PEEK`, `VARPTR`, `FRE` and "Out of memory" all depend on it.
4. **Floats are Microsoft Binary Format, not IEEE 754.** Exponent bias is 128. Rounding is to even (`$ROUNS`), and the polynomial coefficients are in the source.
5. **SIN, LOG, EXP and similar are single precision only** (`DBLTRN=0`).
6. **Running programs rewrite themselves.** `GOTO 100` is stored as a line number, then patched to a memory pointer when it runs. It must be converted back before saving (`SCCPTR`).
7. **Errors reset the stack.** `ERROR` restores the saved stack pointer (`SAVSTK`) from any depth.
8. **Keyboard and events are polled before every statement** (`NEWSTT` calls `CHKINT`). No threads are needed in the core.

### The missing layer (63 routines)

| Group | Count | Routines |
|---|---|---|
| Text screen | 13 | `SCROUT SCRINP SCROLL CLREOL CLRSCN CSRATR CSRDSP SCRATR SCRSTT SWIDTH SETCLR LCPY FKYFMT` |
| Function-key line, character maps | 6 | `FKYADV EDTMAP PRTMAP INFMAP INKMAP MAPSUP` |
| Graphics | 26 | `SETC READC SETATR MAPXYC FETCHC STOREC UPC DOWNC LEFTC RIGHTC TUPC TDOWNC SCANL SCANR SCALXY NREAD NWRITE NSETCX PGINIT PNTINI PIXSIZ GRPSIZ GTASPC GETFBC SETFBC SEGINI` |
| Keyboard, events, input devices | 5 | `KEYINP POLLEV RDPEN RDSTIK RDTRIG` |
| Serial, printer, sound | 8 | `INICOM SNDCOM RECCOM STACOM TRMCOM SETCBF SNDLPT DONOTE` |
| Startup, exit, PEEK/POKE filters | 5 | `GWINI GWTERM GETHED PEKFLT POKFLT` |

The grouping is mine, based on names and call sites.

## 3. Options considered

| Option | Fidelity | Effort | Verdict |
|---|---|---|---|
| **A. C17 port, module by module** | High, if tested against a reference | Medium | **Recommended** |
| B. Hand-translate to x64 assembly | High | Very high | No benefit over C; much harder to debug |
| C. Embed an 8086 emulator around a rebuilt DOS binary | Highest | Low to medium | Good test reference; poor product, still limited to DOS files and 8.3 names |
| D. Mechanically translate assembly to C | High | Medium | Output is unreadable: flags, `SAHF`, code bytes inlined after calls |
| E. New BASIC that looks similar | Low | Low | Would break real `.BAS` files |

**Existing work:**

- [tkchia/GW-BASIC](https://gitlab.com/tkchia/GW-BASIC) makes the 1983 source assemble with MASM or JWasm and supplies the missing routines. It is a DOS program, and its README calls it "mostly working", with serial I/O still stubbed. A possible second opinion on expected output; not used so far.
- [PC-BASIC](https://github.com/robhagemans/pcbasic) is a mature GW-BASIC emulator in Python, under GPLv3. If you only want to *run* old programs, use it today. We can compare outputs with it, but copying its code would put this project under the GPL.

## 4. Architecture

```
 +------------------------------------------------------------+
 | core (portable C17, no Windows headers)                    |
 |  token  list  exec  eval  vars  strings  mbf  fmt  using   |
 |  editor (SCNDRV+SCNEDT)   files (GIO)   gfx (GENGRP+ADVGRP)|
 +-----------------------------+------------------------------+
                               | hal.h  (the 63 routines,
                               |         reduced to ~30 calls)
      +------------------------+-----------------------+
      |                                                |
 +----+-------------------------+        +-------------+------+
 | hal_win: console, keys,      |        | hal_test: scripted |
 | files, sound, serial, print  |        | keys, text screen  |
 +------------------------------+        +--------------------+
```

Milestone 1 has only `win_console.c` behind `hal.h`; redirected input and output serve the automated tests. `hal_test` comes with the editor.

### 4.1 Memory

```c
typedef uint16_t bptr;              /* offset in the BASIC segment, never a C pointer */
struct machine { uint8_t mem[65536 /* + slack */]; bptr txttab, vartab, arytab, strend,
                 fretop, memsiz, stklow, sp, savstk, savtxt; /* ... */ };
```

- Program text, variables, arrays, strings and FOR/GOSUB/WHILE frames stay inside `mem`, in the original layout.
- All access goes through `rd8/rd16/wr8/wr16`. A bad POKE can corrupt the BASIC program but not the host process.
- C function pointers never enter `mem`.
- Expression evaluation recurses on the C stack. The BASIC stack pointer moves by the same amounts as in the original, so "Out of memory" comes at the same depth.
- The layout equals the test reference, so `FRE(0)` matches it. A real 1983 PC had other totals, because its fixed data area differed.

### 4.2 Execution and errors

- The main loop mirrors `NEWSTT`: check traps, save stack and text position, poll keys, dispatch on token.
- `ERROR` becomes one `longjmp` to the main loop. Rule: core code holds no host resources across a call that can raise an error; files belong to the file table.
- `ON ERROR`, `RESUME`, `ERR` and `ERL` use the original error numbers.

### 4.3 Numbers

- `mbf32` and `mbf64` are integer-only software implementations. No C `float` or `double` in results, so output does not vary by compiler.
- Port the original algorithms and coefficients rather than calling `sin()` or `log()`.
- Port `$FOUT` and `PRINT USING` digit by digit. This is where most clones differ.

A quick x64 test of the original random-number constants, compiled with your installed clang, produced `.1213501 .6518610 .8688611 .7297624 .7988530`.

### 4.4 Files

| First byte | Format | Support |
|---|---|---|
| `FF` | Tokenized | Read and write, byte-identical |
| `FE` | Protected (`SAVE ,P`) | Read and write; the XOR scheme is in `GIODSK` |
| `FD` | `BSAVE` memory image | Read and write |
| other | ASCII | Read and write; CP437 by default; with `--utf8` text programs are converted on the way in and out, data files never |

- Every open file has a block above string space, as in the original: 194 bytes plus the record, 57 for a device. `OPEN` and `CLOSE` move the strings to make room. `FIELD` variables point into the block. The numbers that control disk access are kept outside BASIC memory, so a `POKE` cannot misdirect them.
- `CHAIN` moves the variables it keeps up under string space while the next program loads. If the file cannot be read, nothing has changed yet.
- `BSAVE` and `BLOAD` go through the same memory view as `PEEK` and `POKE` (`memory.c`), so they also save and restore the screen.
- `CreateFileW` replaces file control blocks, which gives long names, paths and directories.
- Default extension `.BAS`, Ctrl-Z as end of file, 128-byte default records and `FIELD`/`GET`/`PUT` stay as they were.
- `SAVE` writes a temporary file and then renames it, so a crash cannot destroy a program.

### 4.5 Terminal

**Output.** Microsoft [recommends VT sequences](https://learn.microsoft.com/en-us/windows/console/classic-vs-vt) over the classic console API for new work.

- Keep an 80x25 or 40x25 grid of character plus attribute in memory. This is the truth. `SCRINP` and `SCREEN(r,c)` read the grid, never the terminal.
- Send only changed cells, in one write per frame, wrapped in the alternate screen buffer.
- Map CP437 to Unicode, and the 16 CGA colors to fixed RGB values.
- If the window is under 80x25, show a notice and redraw on resize.
- A program that prints is repainted about 60 times a second, not once per character.
- When output is redirected, skip all of this and write plain text.

**Input.** Use `ReadConsoleInputW`, not VT input. GW-BASIC needs real key codes for `INKEY$` two-byte keys, `KEY` traps and Ctrl-Break. Turn off processed input so Ctrl-C reaches BASIC. Always restore the console mode on exit, including after a crash. Keys go through the original's 32-byte buffer; what does not fit waits in the Windows layer, so pasted programs arrive complete.

**Editor.** `screen.c` and `edit.c` are ports of `SCNDRV.ASM` and `SCNEDT.ASM`. The screen is the edit buffer: a table records for each line whether it ends there, wraps, or ends with a line feed, and Enter reads the logical line under the cursor back from the grid.

**Graphics** (`SCREEN 1`, `SCREEN 2`). Draw into a memory framebuffer, then display it as:

1. Sixel images, [added in Windows Terminal 1.22](https://devblogs.microsoft.com/commandline/windows-terminal-preview-1-22-release). You have 1.25.
2. Half-block characters, as a fallback at reduced resolution.

- `gfx.c` is a port of `GENGRP.ASM` and `ADVGRP.ASM` on a framebuffer with one byte per point. Text in graphics modes is drawn into it as well; the character grid stays the truth for the editor and `SCREEN(r,c)`.
- The program asks the terminal once whether it knows Sixel and how large a cell is (`CSI c`, `CSI 16 t`). A picture is a whole multiple of 320 x 200, centered.
- The picture goes out in strips that end on cell borders, and only strips that changed, about 20 times a second while a program runs. The cursor is part of the picture.
- In half blocks, a character that has not been drawn over is sent as text.

**Events** (`events.c`). A key that a program traps never reaches the key buffer. Traps are checked before every statement, in the order of the original.

### 4.6 Hardware features

| Feature | Behavior |
|---|---|
| `SOUND`, `PLAY`, `BEEP` | Square wave through `waveOut`, with a queue of 32 notes. In the foreground a note waits until the one before it ends |
| `COM1:`, `COM2:` | Windows serial ports or named pipes (`--com1=`). Windows collects what arrives; BASIC sees up to 255 characters, as `LOC` and `LOF` expect. The ports are looked at between statements for `ON COM` |
| `LPT1:` to `LPT3:` | Text files `printer.txt`, `printer2.txt`, `printer3.txt`; another file or a plain-text printer with `--lpt1=`. Not `LPT1.TXT`: Windows takes that name for the device |
| `PEEK`/`POKE` with `DEF SEG` | Real for BASIC's segment; emulated for text and graphics video memory and common BIOS addresses; other reads return 0 |
| `CALL`, `USR`, `BLOAD` of machine code | `BLOAD` loads it, but running it raises an error |
| `INP`/`OUT` | Not done: raises an error. Later perhaps a few emulated ports |
| `PEN`, `STICK`, `STRIG` | Report "not pressed" |

### 4.7 Speed

- FOR loops used as delays will finish almost instantly. `--speed=pc` slows execution to about 1100 statements a second, roughly an IBM PC; the default is full speed. It counts statements, so slow and fast statements take the same time.
- Programs that spin on `INKEY$` would use a whole CPU core. After repeated empty polls, sleep 1 ms.

## 5. Compatibility levels

- **Level 1 (default first target):** everything the 1983 source implements.
- **Level 2:** the disabled features from finding 2, following the documented behavior of GW-BASIC 3.23. **Not planned:** you chose the 1983 feature set.

What that leaves out: many published programs use `RANDOMIZE TIMER`, `VIEW` or `SHELL`. Its behavior has to come from documentation and testing, because it is not in this source.

`SHELL` is not in the 1983 source, so a `.BAS` file from the internet cannot start other programs. It can still change and delete files.

## 6. Build and layout

```
gw-basic-win64/
  src/core/   token.c list.c exec.c eval.c vars.c strings.c mbf.c fmt.c
              print.c using.c files.c
              screen.c edit.c keys.c console.c      (milestone 2)
              gio.c chain.c                         (milestone 3)
              gfx.c play.c events.c memory.c        (milestone 4)
  src/hal/    hal.h win_console.c win_sound.c
              win.h win_ports.c                     (milestone 5)
  res/        icon, version, manifest, pack.py      (milestone 5)
  tests/      run.py files.py ports.py console.py sixel.py  golden/  ref/  unit/
  Makefile
```

- **Compiler:** the LLVM-MinGW clang already on this PC (x64, UCRT). It includes `mingw32-make`, so nothing else needs installing. Keep the code buildable with Visual Studio.
- **Output:** a single `gwbasic.exe`, no runtime to install. `mingw32-make dist` strips it, checks that it uses only DLLs of Windows, and makes the zip. It is not signed.
- **License:** MIT, keeping Microsoft's copyright notice.

## 7. Testing

**The reference is Microsoft's source itself.** `tests/ref` contains a small interpreter that reads the 1983 `.ASM` files and executes them instruction by instruction. Only the missing hardware routines are stubbed. No DOS, emulator or assembler is needed.

1. **Arithmetic and formatting** (`mathcmp.py`): 30 routines, random operands, results compared bit for bit.
2. **Sessions** (`compare.py`): typed lines in, screen text out, compared line by line. Agreed transcripts are stored in `tests/golden`, so everyday tests need no reference.
3. **Random programs** (`fuzz.py`): screen output and tokenized program bytes must be equal.
   With `files`, the programs use data files and `CHAIN`. The reference then runs Microsoft's file code on a simulated MS-DOS disk (`dos.py`), and the files must be equal byte for byte.
   With `ports`, they use printers and serial ports. The reference runs Microsoft's own printer and serial code; the test port returns what is sent and first reports its settings.
4. **Files** (`files.py`): real files on Windows (round trips, errors, large files), and damaged programs into `LOAD`.
5. **Editor** (`edit.py`): random and hand-written key sequences go to Microsoft's screen code and to ours. Before every key the text, colors, line ends, cursor and editor state must be equal. `tests/unit/hal_test.c` replaces the Windows layer for this. The routines that each PC maker had to write are defined once for both sides, so this does not check them against an IBM PC.
   With `graphics` or `events` it types random programs that draw, play or trap keys. The framebuffer, the sequence of notes and the colors must be equal too.
6. **Console** (`console.py`): a real Windows pseudo-console with keystrokes. A second process reads back what the console shows. This console has no Sixel, so it covers the half blocks.
7. **Pictures** (`sixel.py`): decodes the Sixel output for several window and cell sizes and compares every point.
8. **Ports and options** (`ports.py`): printer files, named pipes as serial ports, `--utf8` and the other options. No test uses a real serial port.

## 8. Milestones

| # | Deliverable | Done when |
|---|---|---|
| 1 | **Done.** Core language in line mode: tokenizer, expressions, floats, strings, control flow, `PRINT USING`, error trapping, `LIST`/`RUN`/`LOAD`/`SAVE` | Text programs match the reference |
| 2 | **Done.** Terminal: full-screen editor, colors, `LOCATE`, `INKEY$`, function keys, Ctrl-Break | You can type, edit and run as on a real PC |
| 3 | **Done.** Data files, `CHAIN`, `COMMON`, `FILES`/`KILL`/`NAME` | Random-access files round-trip |
| 4 | **Done.** Sixel, graphics, sound, events | `CIRCLE`, `PAINT`, `DRAW`, `PLAY` work |
| 5 | **Done.** Serial, printer, packaging | One file to download and run |

Milestone 1 comes first because every later part depends on floats, tokens and the memory layout being right.

## 9. Risks

| Risk | Response |
|---|---|
| Sixel too slow for animation | Works in Windows Terminal; frame rate is capped and only changed strips are sent. Fast animation can still show less than every step |
| Number formatting differs in the last digit | Port the assembly directly; large reference test set |
| Windows Terminal takes some keys (F11, Alt+Enter) | Document them; offer alternate bindings |
| The reference interpreter has its own bugs | Every difference is traced in the assembly before either side is changed |
| Programs that rely on machine code | Out of scope; clear error message |

## 10. Decisions taken

1. **Compatibility target:** the 1983 source only.
2. **Graphics:** in the terminal, with Sixel.
3. **Language:** C17.
