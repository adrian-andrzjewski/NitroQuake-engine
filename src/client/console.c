/*
Copyright (C) 1996-1997 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
/* NitroQuake modifications: see Git history for dates and details (notice: 2026-11-18). */
// console.c

#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "common.h"
#include "cvar.h"
#include "client.h"
#include "cmd.h"
#include "console.h"
#include "draw.h"
#include "host.h"
#include "keys.h"
#include "render.h"
#include "screen.h"
#include "sound.h"
#include "sys.h"
#include "vid.h"
#include "zone.h"

#ifdef NQ_NATIVE_3DFX_ENGINE
#include "renderer/r_native_frame.h"
#endif

#ifdef BENCH486
#include "tests/bench486/bench486_console.h"
#endif

#include "client/asm_consolecheckresize.h"
#include "client/asm_consoleoutput.h"

int 		con_linewidth;

float		con_cursorspeed = 4;

#define		CON_TEXTSIZE	ccr_textsize

qboolean 	con_forcedup;		// because no entities to refresh

int			con_totallines;		// total lines in console scrollback
int			con_backscroll;		// lines up from bottom to display
int			con_current;		// where next message will be printed
int			con_x;				// offset in current line for next print
char		*con_text=0;

cvar_t		con_notifytime = {"con_notifytime","3"};		//seconds

#define	NUM_CON_TIMES ccr_notify_count
float		con_times[NUM_CON_TIMES];	// realtime time the line was generated
								// for transparent notify lines

typedef char console_resize_notify_count_must_match[
	(sizeof(con_times) / sizeof(con_times[0]) == ccr_notify_count) ? 1 : -1];

int			con_vislines;

qboolean	con_debuglog;

#define		MAXCMDLINE	256
#include "client/asm_consoleinput.h"
extern	char	key_lines[32][MAXCMDLINE];
extern	int		edit_line;
extern	int		key_linepos;
		

typedef char console_input_key_lines_layout_must_match[
		(sizeof(key_lines) == 32U * ci_key_line_bytes) ? 1 : -1];

qboolean	con_initialized;

int			con_notifylines;		// scan lines to clear for notify lines

extern void M_Menu_Main_f (void);

/*
================
Con_ToggleConsole_f
================
*/
void Con_ToggleConsole_f (void)
{
	if (key_dest == key_console)
	{
		if (cls.state == ca_connected)
		{
			key_dest = key_game;
			key_lines[edit_line][1] = 0;	// clear any typing
			key_linepos = 1;
		}
		else
		{
			M_Menu_Main_f ();
		}
	}
	else
		key_dest = key_console;
	
	SCR_EndLoadingPlaque ();
	memset (con_times, 0, sizeof(con_times));
}

/*
================
Con_Clear_f
================
*/
void Con_Clear_f (void)
{
	if (con_text)
		Q_memset (con_text, ' ', CON_TEXTSIZE);
}

						
/*
================
Con_ClearNotify
================
*/
void Con_ClearNotify (void)
{
	int		i;
	
	for (i=0 ; i<NUM_CON_TIMES ; i++)
		con_times[i] = 0;
}

						
/*
================
Con_MessageMode_f
================
*/
extern qboolean team_message;

void Con_MessageMode_f (void)
{
	key_dest = key_message;
	team_message = false;
}

						
/*
================
Con_MessageMode2_f
================
*/
void Con_MessageMode2_f (void)
{
	key_dest = key_message;
	team_message = true;
}

						
/*
================
Con_CheckResize

If the line width has changed, reformat the buffer.
================
*/
#if defined(BENCH486) && defined(ASM486_SCREEN_CONSOLE_SETUP)
#define CON_CHECK_RESIZE_C_ENTRY Con_CheckResize_C
#else
#define CON_CHECK_RESIZE_C_ENTRY Con_CheckResize
#endif

#if !defined(ASM486_SCREEN_CONSOLE_SETUP) || defined(BENCH486)
void CON_CHECK_RESIZE_C_ENTRY (void)
{
	int		i, j, width, oldwidth, oldtotallines, numlines, numchars;
	char	tbuf[CON_TEXTSIZE];

	width = (vid.width >> 3) - 2;

	if (width == con_linewidth)
		return;

	if (width < 1)			// video hasn't been initialized yet
	{
		width = 38;
		con_linewidth = width;
		con_totallines = CON_TEXTSIZE / con_linewidth;
		Q_memset (con_text, ' ', CON_TEXTSIZE);
	}
	else
	{
		oldwidth = con_linewidth;
		con_linewidth = width;
		oldtotallines = con_totallines;
		con_totallines = CON_TEXTSIZE / con_linewidth;
		numlines = oldtotallines;

		if (con_totallines < numlines)
			numlines = con_totallines;

		numchars = oldwidth;
	
		if (con_linewidth < numchars)
			numchars = con_linewidth;

		Q_memcpy (tbuf, con_text, CON_TEXTSIZE);
		Q_memset (con_text, ' ', CON_TEXTSIZE);

		for (i=0 ; i<numlines ; i++)
		{
			for (j=0 ; j<numchars ; j++)
			{
				con_text[(con_totallines - 1 - i) * con_linewidth + j] =
						tbuf[((con_current - i + oldtotallines) %
							  oldtotallines) * oldwidth + j];
			}
		}

		Con_ClearNotify ();
	}

	con_backscroll = 0;
	con_current = con_totallines - 1;
}
#endif

#undef CON_CHECK_RESIZE_C_ENTRY

#if defined(BENCH486) && defined(ASM486_SCREEN_CONSOLE_SETUP)
#include "tests/bench486/bench486_conresize.h"
#endif


/*
================
Con_Init
================
*/
void Con_Init (void)
{
#define MAXGAMEDIRLEN	1000
	char	temp[MAXGAMEDIRLEN+1];
	char	*t2 = "/qconsole.log";

	con_debuglog = COM_CheckParm("-condebug");

	if (con_debuglog)
	{
		if (strlen (com_gamedir) < (MAXGAMEDIRLEN - strlen (t2)))
		{
			sprintf (temp, "%s%s", com_gamedir, t2);
			unlink (temp);
		}
	}

	con_text = Hunk_AllocName (CON_TEXTSIZE, "context");
	Q_memset (con_text, ' ', CON_TEXTSIZE);
	con_linewidth = -1;
	Con_CheckResize ();
	
	Con_Printf ("Console initialized.\n");

//
// register our commands
//
	Cvar_RegisterVariable (&con_notifytime);

	Cmd_AddCommand ("toggleconsole", Con_ToggleConsole_f);
	Cmd_AddCommand ("messagemode", Con_MessageMode_f);
	Cmd_AddCommand ("messagemode2", Con_MessageMode2_f);
	Cmd_AddCommand ("clear", Con_Clear_f);
	con_initialized = true;
}


/*
===============
Con_Linefeed
===============
*/
#if defined(ASM486_CONSOLE_INPUT)
#define CON_LINEFEED_C_ENTRY Con_Linefeed_Console_C
#define CON_LINEFEED_C_CALL Con_Linefeed_Console_C
#define CON_PRINT_C_ENTRY Con_Print_Console_C
#else
#define CON_LINEFEED_C_ENTRY Con_Linefeed
#define CON_LINEFEED_C_CALL Con_Linefeed
#define CON_PRINT_C_ENTRY Con_Print
#endif

#if defined(BENCH486)
int con_print_cr_bench;
#define CON_PRINT_CR_STATE con_print_cr_bench
#define CON_PRINT_LOCAL_SOUND Bench486ConPrintSound
#else
static int con_print_cr;
#define CON_PRINT_CR_STATE con_print_cr
#define CON_PRINT_LOCAL_SOUND S_LocalSound
#endif

#if !defined(ASM486_CONSOLE_INPUT) || defined(BENCH486)
void CON_LINEFEED_C_ENTRY (void)
{
	con_x = 0;
	con_current++;
	Q_memset (&con_text[(con_current%con_totallines)*con_linewidth]
	, ' ', con_linewidth);
}
#endif

/*
================
Con_Print

Handles cursor positioning, line wrapping, etc
All console printing must go through this in order to be logged to disk
If no console is visible, the notify window will pop up.
================
*/
#if !defined(ASM486_CONSOLE_INPUT) || defined(BENCH486)
void CON_PRINT_C_ENTRY (char *txt)
{
	int		y;
	int		c, l;
	int		mask;
	
	con_backscroll = 0;

	if (txt[0] == 1)
	{
		mask = 128;		// go to colored text
		CON_PRINT_LOCAL_SOUND ("misc/talk.wav");
	// play talk wav
		txt++;
	}
	else if (txt[0] == 2)
	{
		mask = 128;		// go to colored text
		txt++;
	}
	else
		mask = 0;


	while ( (c = *txt) )
	{
	// count word length
		for (l=0 ; l< con_linewidth ; l++)
			if ( txt[l] <= ' ')
				break;

	// word wrap
		if (l != con_linewidth && (con_x + l > con_linewidth) )
			con_x = 0;

		txt++;

		if (CON_PRINT_CR_STATE)
		{
			con_current--;
			CON_PRINT_CR_STATE = false;
		}

		
		if (!con_x)
		{
			CON_LINEFEED_C_CALL ();
		// mark time for transparent overlay
			if (con_current >= 0)
				con_times[con_current % NUM_CON_TIMES] = realtime;
		}

		switch (c)
		{
		case '\n':
			con_x = 0;
			break;

		case '\r':
			con_x = 0;
			CON_PRINT_CR_STATE = 1;
			break;

		default:	// display character and advance
			y = con_current % con_totallines;
			con_text[y*con_linewidth+con_x] = c | mask;
			con_x++;
			if (con_x >= con_linewidth)
				con_x = 0;
			break;
		}
		
	}
}
#endif

#undef CON_PRINT_CR_STATE
#undef CON_PRINT_LOCAL_SOUND
#undef CON_PRINT_C_ENTRY
#undef CON_LINEFEED_C_CALL
#undef CON_LINEFEED_C_ENTRY


/*
================
Con_DebugLog
================
*/
#if defined(BENCH486) && defined(ASM486_CONSOLE_INPUT)
#define CON_DEBUGLOG_C_ENTRY Con_DebugLog_Console_C
#define CON_PRINTF_C_ENTRY Con_Printf_Console_C
#define CON_DPRINTF_C_ENTRY Con_DPrintf_Console_C
#define CON_DEBUGLOG_C_CALL Con_DebugLog_Console_C
#define CON_PRINTF_C_CALL Con_Printf_Console_C
#define CON_PRINT_C_CALL Con_Print_Console_C
#elif defined(BENCH486)
#define CON_DEBUGLOG_C_ENTRY Con_DebugLog
#define CON_PRINTF_C_ENTRY Con_Printf
#define CON_DPRINTF_C_ENTRY Con_DPrintf
#define CON_DEBUGLOG_C_CALL Con_DebugLog
#define CON_PRINTF_C_CALL Con_Printf
#define CON_PRINT_C_CALL Con_Print
#else
#define CON_DEBUGLOG_C_ENTRY Con_DebugLog
#define CON_PRINTF_C_ENTRY Con_Printf
#define CON_DPRINTF_C_ENTRY Con_DPrintf
#define CON_DEBUGLOG_C_CALL Con_DebugLog
#define CON_PRINTF_C_CALL Con_Printf
#define CON_PRINT_C_CALL Con_Print
#endif

#if defined(BENCH486)
#define CON_OUTPUT_OPEN Bench486ConsoleOutputOpen
#define CON_OUTPUT_WRITE Bench486ConsoleOutputWrite
#define CON_OUTPUT_CLOSE Bench486ConsoleOutputClose
#define CON_OUTPUT_SYS_PRINTF Bench486ConsoleOutputSysPrintf
#define CON_OUTPUT_UPDATE_SCREEN Bench486ConsoleOutputUpdateScreen
#else
#define CON_OUTPUT_OPEN open
#define CON_OUTPUT_WRITE write
#define CON_OUTPUT_CLOSE close
#define CON_OUTPUT_SYS_PRINTF Sys_Printf
#define CON_OUTPUT_UPDATE_SCREEN SCR_UpdateScreen
#endif

#if !defined(ASM486_CONSOLE_INPUT) || defined(BENCH486)
void CON_DEBUGLOG_C_ENTRY (char *file, char *fmt, ...)
{
    va_list argptr; 
    static char data[1024];
    int fd;
    
    va_start(argptr, fmt);
    vsprintf(data, fmt, argptr);
    va_end(argptr);
    fd = CON_OUTPUT_OPEN(file, O_WRONLY | O_CREAT | O_APPEND, 0666);
    CON_OUTPUT_WRITE(fd, data, strlen(data));
    CON_OUTPUT_CLOSE(fd);
}
#endif


/*
================
Con_Printf

Handles cursor positioning, line wrapping, etc
================
*/
#define	MAXPRINTMSG	4096
// FIXME: make a buffer size safe vsprintf?
#if !defined(ASM486_CONSOLE_INPUT) || defined(BENCH486)
void CON_PRINTF_C_ENTRY (char *fmt, ...)
{
	va_list		argptr;
	char		msg[MAXPRINTMSG];
	static qboolean	inupdate;
	
	va_start (argptr,fmt);
	vsprintf (msg,fmt,argptr);
	va_end (argptr);
	
// also echo to debugging console
	CON_OUTPUT_SYS_PRINTF ("%s", msg);	// also echo to debugging console

// log all messages to file
	if (con_debuglog)
		CON_DEBUGLOG_C_CALL (va("%s/qconsole.log",com_gamedir), "%s", msg);

	if (!con_initialized)
		return;
		
	if (cls.state == ca_dedicated)
		return;		// no graphics mode

// write it to the scrollable buffer
	CON_PRINT_C_CALL (msg);
	
// update the screen if the console is displayed
	if (cls.signon != SIGNONS && !scr_disabled_for_loading )
	{
#ifdef NQ_NATIVE_3DFX_ENGINE
		if (R_NativeFrameDefersConsoleUpdate ())
			return;
#endif
	// protect against infinite loop if something in SCR_UpdateScreen calls
	// Con_Printd
		if (!inupdate)
		{
			inupdate = true;
			CON_OUTPUT_UPDATE_SCREEN ();
			inupdate = false;
		}
	}
}
#endif

/*
================
Con_DPrintf

A Con_Printf that only shows up if the "developer" cvar is set
================
*/
#if !defined(ASM486_CONSOLE_INPUT) || defined(BENCH486)
void CON_DPRINTF_C_ENTRY (char *fmt, ...)
{
	va_list		argptr;
	char		msg[MAXPRINTMSG];
		
	if (!developer.value)
		return;			// don't confuse non-developers with techie stuff...

	va_start (argptr,fmt);
	vsprintf (msg,fmt,argptr);
	va_end (argptr);
	
	CON_PRINTF_C_CALL ("%s", msg);
}
#endif

#undef CON_OUTPUT_UPDATE_SCREEN
#undef CON_OUTPUT_SYS_PRINTF
#undef CON_OUTPUT_CLOSE
#undef CON_OUTPUT_WRITE
#undef CON_OUTPUT_OPEN
#undef CON_PRINT_C_CALL
#undef CON_PRINTF_C_CALL
#undef CON_DEBUGLOG_C_CALL
#undef CON_DPRINTF_C_ENTRY
#undef CON_PRINTF_C_ENTRY
#undef CON_DEBUGLOG_C_ENTRY


/*
==================
Con_SafePrintf

Okay to call even when the screen can't be updated
==================
*/
void Con_SafePrintf (char *fmt, ...)
{
	va_list		argptr;
	char		msg[1024];
	int			temp;
		
	va_start (argptr,fmt);
	vsprintf (msg,fmt,argptr);
	va_end (argptr);

	temp = scr_disabled_for_loading;
	scr_disabled_for_loading = true;
	Con_Printf ("%s", msg);
	scr_disabled_for_loading = temp;
}


/*
==============================================================================

DRAWING

==============================================================================
*/


/*
================
Con_DrawInput

The input line scrolls horizontally if typing goes beyond the right edge
================
*/
#if defined(ASM486_CONSOLE_INPUT) && defined(BENCH486)
#define CON_DRAW_INPUT_C Con_DrawInput_Console_C
#else
#define CON_DRAW_INPUT_C Con_DrawInput
#endif

#if !defined(ASM486_CONSOLE_INPUT) || defined(BENCH486)
void CON_DRAW_INPUT_C (void)
{
	int		y;
	int		i;
	char	*text;

	if (key_dest != key_console && !con_forcedup)
		return;		// don't draw anything

	text = key_lines[edit_line];
	
// add the cursor frame
	text[key_linepos] = 10+((int)(realtime*con_cursorspeed)&1);
	
// fill out remainder with spaces
	for (i=key_linepos+1 ; i< con_linewidth ; i++)
		text[i] = ' ';
		
//	prestep if horizontally scrolling
	if (key_linepos >= con_linewidth)
		text += 1 + key_linepos - con_linewidth;
		
// draw it
	y = con_vislines-16;

	for (i=0 ; i<con_linewidth ; i++)
		Draw_Character ( (i+1)<<3, con_vislines - 16, text[i]);

// remove cursor
	key_lines[edit_line][key_linepos] = 0;
}
#endif

#undef CON_DRAW_INPUT_C


/*
================
Con_DrawNotify

Draws the last few lines of output transparently over the game top
================
*/
#if defined(ASM486_CONSOLE_NOTIFY) && defined(BENCH486)
#define CON_DRAW_NOTIFY_C Con_DrawNotify_Console_C
#else
#define CON_DRAW_NOTIFY_C Con_DrawNotify
#endif

#if !defined(ASM486_CONSOLE_NOTIFY) || defined(BENCH486)
void CON_DRAW_NOTIFY_C (void)
{
	int		x, v;
	char	*text;
	int		i;
	float	time;
	extern char chat_buffer[];

	v = 0;
	for (i= con_current-NUM_CON_TIMES+1 ; i<=con_current ; i++)
	{
		if (i < 0)
			continue;
		time = con_times[i % NUM_CON_TIMES];
		if (time == 0)
			continue;
		time = realtime - time;
		if (time > con_notifytime.value)
			continue;
		text = con_text + (i % con_totallines)*con_linewidth;
		
		clearnotify = 0;
		scr_copytop = 1;

		for (x = 0 ; x < con_linewidth ; x++)
			Draw_Character ( (x+1)<<3, v, text[x]);

		v += 8;
	}


	if (key_dest == key_message)
	{
		clearnotify = 0;
		scr_copytop = 1;
	
		x = 0;
		
		Draw_String (8, v, "say:");
		while(chat_buffer[x])
		{
			Draw_Character ( (x+5)<<3, v, chat_buffer[x]);
			x++;
		}
		Draw_Character ( (x+5)<<3, v, 10+((int)(realtime*con_cursorspeed)&1));
		v += 8;
	}
	
	if (v > con_notifylines)
		con_notifylines = v;
}
#endif

#undef CON_DRAW_NOTIFY_C

/*
================
Con_DrawConsole

Draws the console with the solid background
The typing input line at the bottom should only be drawn if typing is allowed
================
*/
#if defined(ASM486_CONSOLE_DRAW) && defined(BENCH486)
#define CON_DRAW_CONSOLE_C Con_DrawConsole_Console_C
#else
#define CON_DRAW_CONSOLE_C Con_DrawConsole
#endif

#if !defined(ASM486_CONSOLE_DRAW) || defined(BENCH486)
void CON_DRAW_CONSOLE_C (int lines, qboolean drawinput)
{
	int				i, x, y;
	int				rows;
	char			*text;
	int				j;
	
	if (lines <= 0)
		return;

// draw the background
	Draw_ConsoleBackground (lines);

// draw the text
	con_vislines = lines;

	rows = (lines-16)>>3;		// rows of text to draw
	y = lines - 16 - (rows<<3);	// may start slightly negative

	for (i= con_current - rows + 1 ; i<=con_current ; i++, y+=8 )
	{
		j = i - con_backscroll;
		if (j<0)
			j = 0;
		text = con_text + (j % con_totallines)*con_linewidth;

		for (x=0 ; x<con_linewidth ; x++)
			Draw_Character ( (x+1)<<3, y, text[x]);
	}

// draw the input prompt, user text, and cursor if desired
	if (drawinput)
		Con_DrawInput ();
}
#endif

#undef CON_DRAW_CONSOLE_C


/*
==================
Con_NotifyBox
==================
*/
void Con_NotifyBox (char *text)
{
	double		t1, t2;

	if (COM_CheckParm ("-forcquit"))
	{
		Con_Printf ("%s", text);
		return;
	}

// during startup for sound / cd warnings
	Con_Printf("\n\n\35\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\37\n");

	Con_Printf (text);

	Con_Printf ("Press a key.\n");
	Con_Printf("\35\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\37\n");

	key_count = -2;		// wait for a key down and up
	key_dest = key_console;

	do
	{
		t1 = Sys_FloatTime ();
		SCR_UpdateScreen ();
		Sys_SendKeyEvents ();
		t2 = Sys_FloatTime ();
		realtime += t2-t1;		// make the cursor blink
	} while (key_count < 0);

	Con_Printf ("\n");
	key_dest = key_game;
	realtime = 0;				// put the cursor back to invisible
}

