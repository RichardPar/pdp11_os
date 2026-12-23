# tui: a text-mode windowing toolkit

`include/tui.h` and `libtui.a`: windows with frames, titles and shadows, a menu bar with
pull-down menus, tables of choices in columns, message boxes, input fields, lists and a
text viewer, on a terminal. It is in the manner of the DOS toolkits of the 1990s. `bbsadm`
is written with it, and `tuidemo` shows it off (a table of choices
in two columns, as in the old system information programs).

    #include <tui.h>
    ...
    tui_init(0);                         /* raw keys, the screen's size */
    tui_menubar(bar, 3);                 /* optional */
    tui_status(" ~F1~ Help  ~F10~ Menu  ~Alt-X~ Quit");
    for (;;) {
        k = tui_event(-1);               /* refreshes; menu commands come back as TK_CMD + number */
        if (k >= TK_CMD) ...
    }
    tui_end();

Link with `libtui.a` before `libc.a`; the build does it for you with `$O/libtui.a`.
Nothing to set up on the terminal: `tui_init` asks it its size (`ESC[6n`), and falls back
to `$LINES` and `$COLUMNS`, or 80 by 24.

## The screen

Everything is drawn in memory, and `tui_refresh` sends only what changed, with the cursor
moved as little as it can. Windows keep their own cells and are put together from the
bottom up, so what is under a window comes back when it is closed. The `tui_event`,
the dialogs and `tui_popup` refresh for themselves; when drawing your own window, call
`tui_refresh()` after.

A colour is `TUI_ATTR(foreground, background)` with `TC_*`: the PC's 16 for the foreground,
the first 8 for the background. The colours of everything the toolkit draws are in
`tui_colors`, a `struct tui_theme`; `tui_theme_dark()` is the default (black, which is also the cheapest to send: the desktop is blank),
`tui_theme_blue()` is the old toolkits' blue, and `tui_theme_mono()` a plainer one (`tui_init(TUI_NOCOLOR)`).

Characters are the PC's (code page 437): `\304` is a horizontal line, `\311` a double corner,
`TCH_SHADE2` a hatching; `TUI_FRAME_SINGLE` and `TUI_FRAME_DOUBLE` are the eight characters of a
frame for `tui_box`. They go to the terminal as it can show them (`tui_charset`, or the
variable `TUI_CHARS`):

| | |
|---|---|
| `acs` (the default) | the DEC line drawing, `ESC ( 0`: works over a 7-bit link, on xterm, the Linux console and DEC terminals |
| `utf8` | Unicode, for terminals that have it |
| `437` | the PC's own bytes, for a PC terminal program |
| `ascii` | `+ - |` and `#` for what has no line |

## Windows

    tui_win *w = tui_window(x, y, width, height, "Title", TW_DOUBLE | TW_SHADOW);
    tui_puts(w, 1, 1, "Hello", -1);             /* inside the frame; -1: the window's colour */
    tui_hotputs(w, 1, 3, "~O~pen", tui_colors.text, tui_colors.hot);
    tui_refresh();
    tui_close(w);

`x` or `y` less than 0 centres it. The frame is part of the size; `tui_width` and `tui_height`
are the inside. `TW_NONE`, `TW_SINGLE`, `TW_DOUBLE` for the frame, `TW_SHADOW` for the shadow.
`tui_raise`, `tui_move`, `tui_retitle`, `tui_clear`, `tui_fill`, `tui_printf`, `tui_box`,
`tui_hline`, `tui_vline`, `tui_progress` and `tui_cursor` do the rest. In a string `~x~` shows the
`x` in the hot colour.

## Keys

`tui_getkey(ms)` is a character, `TK_UP` and the rest, `TK_F(n)`, `TK_ALT('x')`, `TK_CTRL('x')`;
`TK_NONE` when the time passed and -2 at the end of the input (a hang-up). Telnet's CR NUL and
CR LF are dealt with, and a lone Esc is told from a key's escape sequence by a wait of 80 ms.

## Menus

    static const struct tui_item filem[] = {
        {"~O~pen", CMD_OPEN, TK_F(3), 0},
        {"~S~ave", CMD_SAVE, TK_CTRL('s'), TI_DISABLED},
        TUI_SEP,
        {"~Q~uit", CMD_QUIT, TK_ALT('x'), 0},
    };
    static const struct tui_menu bar[] = {{"~F~ile", filem, 4}, ...};

`tui_menubar(bar, n)` puts the bar on the top row. `tui_event` opens it on F10 or an alt-letter,
finds the shortcut keys, and returns `TK_CMD + the command`. `tui_menuenable(cmd, on)` and
`tui_menucheck(cmd, on)` change items afterwards.

`tui_popup(x, y, title, items, n)` is a menu of its own, and gives the command or -1. Items with
`TI_COLUMN` start a new column, `TI_HEAD` is a heading and `TI_DEFAULT` where the highlight starts: a
table of choices, with Left and Right going between the columns.

## Dialogs

| | |
|---|---|
| `tui_msgbox(title, text, TB_OK / TB_OKCANCEL / TB_YESNO / TB_YESNOCANCEL)` | `TR_OK`, `TR_YES`, `TR_NO`, `TR_CANCEL` |
| `tui_input(title, prompt, buf, max)`, `tui_inputf(..., TF_HIDE)` | 1, or 0 for Esc; `TF_HIDE` shows stars |
| `tui_pick(title, items, n, selected)` | the number, or -1; a letter goes to the next that starts with it |
| `tui_view(title, text)` | the text to read |

`tui_suspend()` and `tui_resume()` give the terminal back for a while: to run an editor, or a
program that does its own screen.

## The demo

`tuidemo` in `/bin`: the F10 menu, the table of choices, and each dialog. Try `TUI_CHARS=ascii tuidemo` or
`utf8` to see the characters change.
