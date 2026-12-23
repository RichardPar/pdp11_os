/* tuidemo: what libtui does: a menu bar, a table of choices in two columns,
 * and the dialogs.  F10 or alt-F, alt-H open the bar; Esc leaves. */
#include <libc.h>
#include <tui.h>

enum { C_NONE, C_OVER, C_HW, C_BUS, C_IRQ, C_MEM, C_DISK, C_TEXT, C_ABOUT, C_QUIT, C_ASK, C_LIST, C_VIEW, C_PROG, C_MONO, C_TABLE };

static const struct tui_item filem[] = {
	{"~T~able of choices", C_TABLE, TK_F(2), 0},
	{"~I~nput a name", C_ASK, TK_F(3), 0},
	{"~L~ist to pick from", C_LIST, TK_F(4), 0},
	{"~R~ead a text", C_VIEW, TK_F(5), 0},
	{"~P~rogress", C_PROG, 0, 0},
	TUI_SEP,
	{"~Q~uit", C_QUIT, TK_ALT('x'), 0},
};
static const struct tui_item optm[] = {
	{"~M~onochrome", C_MONO, 0, 0},
	{"Disabled", C_NONE, 0, TI_DISABLED},
};
static const struct tui_item helpm[] = {
	{"~A~bout", C_ABOUT, TK_F(1), 0},
};
static const struct tui_menu bar[] = {
	{"~F~ile", filem, 7},
	{"~O~ptions", optm, 2},
	{"~H~elp", helpm, 1},
};

static const struct tui_item sysmenu[] = {
	{"Information", 0, 0, TI_HEAD},
	{"~S~ystem Overview", C_OVER, 0, 0},
	{"~H~ardware ID Image", C_HW, 0, 0},
	{"System ~M~anagement Info", C_MEM, 0, 0},
	{"PC~I~ Bus Info", C_BUS, 0, 0},
	{"I~D~E Bus Info", C_DISK, 0, 0},
	{"~I~RQ Routing Info", C_IRQ, 0, TI_DISABLED},
	{"Utility", 0, 0, TI_HEAD | TI_COLUMN},
	{"I/O ~P~ort Browser", C_BUS, 0, 0},
	{"M~e~mory Browser", C_MEM, 0, 0},
	{"~T~ext File Editor", C_TEXT, 0, TI_DEFAULT},
	TUI_SEP,
	{"Settings", 0, 0, TI_HEAD},
	{"~S~tart-Up Options", C_ABOUT, 0, 0},
};

static const char *const names[] = {"Alpha", "Bravo", "Charlie", "Delta", "Echo", "Foxtrot", "Golf", "Hotel",
	"India", "Juliet", "Kilo", "Lima", "Mike", "November", "Oscar", "Papa", "Quebec", "Romeo"};

static void progress(void)
{
	tui_win *w = tui_window(-1, -1, 44, 5, "Working", TW_DOUBLE | TW_SHADOW);
	int i;
	for (i = 0; i <= 100; i += 4) {
		tui_clear(w);
		tui_printf(w, 1, 0, -1, "%3d%%", i);
		tui_progress(w, 1, 1, 40, i);
		tui_refresh();
		tui_getkey(30);
	}
	tui_close(w);
}

static void act(int c)
{
	char b[40] = "PDP-11";
	int r;
	switch (c) {
	case C_TABLE:
		r = tui_popup(-1, -1, "System Information Menu", sysmenu, sizeof sysmenu / sizeof sysmenu[0]);
		if (r > 0)
			act(r);
		break;
	case C_ABOUT:
		tui_msgbox("About", "tui: a text-mode windowing toolkit\nfor the PDP-11\n\nSee docs/tui.md", TB_OK);
		break;
	case C_ASK:
		if (tui_input("Name", "What shall we call it?", b, sizeof b))
			tui_msgbox("Hello", b, TB_OK);
		break;
	case C_LIST:
		r = tui_pick("Pick one", names, 18, 0);
		if (r >= 0)
			tui_msgbox("You chose", names[r], TB_OK);
		break;
	case C_VIEW:
		tui_view("Read me", "Windows have frames, titles and shadows.\n\nThey are drawn in memory and\nonly what changed is sent.\n\n"
			 "Menus have hot letters and shortcut keys:\nF10 opens the bar, or Alt and its letter.\n\n"
			 "Lines of text to scroll:\n1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n11\n12\n13\n14\n15\n16\n17\n18\n19\n20\n21\n22\n23\n24\n25\n26\n27\n28\nThe end.\n");
		break;
	case C_PROG:
		progress();
		break;
	case C_MONO:
		tui_theme_mono();
		break;
	case C_OVER: case C_HW: case C_BUS: case C_IRQ: case C_MEM: case C_DISK: case C_TEXT:
		tui_msgbox("Chosen", "That is as far as the demo goes.", TB_OK);
		break;
	}
}

int main(void)
{
	int k;

	if (tui_init(0) < 0) {
		fdprintf(2, "tuidemo: this needs a terminal\n");
		return 1;
	}
	tui_menubar(bar, 3);
	tui_status(" ~F1~ About  ~F2~ Table  ~F3~ Input  ~F4~ List  ~F5~ Read  ~F10~ Menu  ~Alt-X~ Quit");
	act(C_TABLE);
	for (;;) {
		k = tui_event(-1);
		if (k == -2 || k == TK_CMD + C_QUIT)
			break;
		if (k == TK_ESC && tui_msgbox("Quit", "Leave the demo?", TB_YESNO) == TR_YES)
			break;
		if (k >= TK_CMD)
			act(k - TK_CMD);
	}
	tui_end();
	return 0;
}
