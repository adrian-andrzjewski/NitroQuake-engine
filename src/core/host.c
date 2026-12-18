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
// host.c -- coordinates spawning and killing of local servers

#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "cdaudio.h"
#include "bspfile.h"
#include "cmd.h"
#include "console.h"
#include "cvar.h"
#include "client.h"
#include "draw.h"
#include "host.h"
#include "host_assets.h"
#include "input.h"
#include "keys.h"
#include "menu.h"
#include "model.h"
#include "net.h"
#include "protocol.h"
#include "progs.h"
#include "render.h"
#include "screen.h"
#include "sbar.h"
#include "server.h"
#include "sound.h"
#include "sys.h"
#include "vid.h"
#include "view.h"
#include "wad.h"
#include "zone.h"

#ifdef NQ_NATIVE_3DFX_ENGINE
#include "renderer/r_native_lifecycle.h"
#include "renderer/r_native_frame.h"

static void Host_ReportNativeLifecycle(const char *phase,
		r_native_life_result_t result)
{
	if (result != R_NATIVE_LIFE_OK)
		printf ("Native 3dfx %s returned lifecycle status %d\n",
				phase, (int)result);
}
#endif
#include "nitroquake_version.h"
#include "tests/bench486/bench486_profile.h"

#define MINIMUM_MEMORY			0x550000
#define MINIMUM_MEMORY_LEVELPAK	(MINIMUM_MEMORY + 0x100000)

const char nitroquake_version[] = NITROQUAKE_VERSION_STRING;
const char nitroquake_build[] = NITROQUAKE_BUILD_STRING;

#ifdef BENCH486
/* Correctness replays need deterministic presentation time as well as physics
 * time: notification expiry and HUD animation read realtime directly. */
static qboolean bench486_parity_clock;
static qboolean bench486_gameplay_clock;
#endif

#if defined(BENCH486) && defined(ASM486_SCREEN_CENTER_STRING)
extern int bench486_screen_center_trace_active;
extern void Bench486ScreenCenterTraceGlyph (int phase, int x, int y, int character);
#endif

/*

A server can allways be started, even if the system started out as a client
to a remote system.

A client can NOT be started if the system started as a dedicated server.

Memory is cleared / released when a server or client begins, not when they end.

*/

quakeparms_t host_parms;

qboolean	host_initialized;		// true if into command execution

double		host_frametime;
double		host_time;
double		realtime;				// without any filtering or bounding
double		oldrealtime;			// last frame run
int			host_framecount;

int			host_hunklevel;

int			minimum_memory;

client_t	*host_client;			// current client

jmp_buf 	host_abortserver;

byte		*host_basepal;
byte		*host_colormap;

byte *Host_GetColormap (void)
{
	return host_colormap;
}

cvar_t	host_framerate = {"host_framerate","0"};	// set for slow motion
cvar_t	host_speeds = {"host_speeds","0"};			// set for running times

cvar_t	sys_ticrate = {"sys_ticrate","0.05"};
cvar_t	serverprofile = {"serverprofile","0"};

cvar_t	fraglimit = {"fraglimit","0",false,true};
cvar_t	timelimit = {"timelimit","0",false,true};
cvar_t	teamplay = {"teamplay","0",false,true};

cvar_t	samelevel = {"samelevel","0"};
cvar_t	noexit = {"noexit","0",false,true};

#ifdef QUAKE2
cvar_t	developer = {"developer","1"};	// should be 0 for release!
#else
cvar_t	developer = {"developer","0"};
#endif

cvar_t	skill = {"skill","1"};						// 0 - 3
cvar_t	deathmatch = {"deathmatch","0"};			// 0, 1, or 2
cvar_t	coop = {"coop","0"};			// 0 or 1

cvar_t	pausable = {"pausable","1"};

cvar_t	temp1 = {"temp1","0"};


/*
================
Host_EndGame
================
*/
void Host_EndGame (char *message, ...)
{
	va_list		argptr;
	char		string[1024];
	
#ifdef NQ_NATIVE_3DFX_ENGINE
	Host_ReportNativeLifecycle ("frame abort",
			R_NativeEngineAbortFrame ());
#endif
	
	va_start (argptr,message);
	vsprintf (string,message,argptr);
	va_end (argptr);
	Con_DPrintf ("Host_EndGame: %s\n",string);
	
	if (sv.active)
		Host_ShutdownServer (false);

	if (cls.state == ca_dedicated)
		Sys_Error ("Host_EndGame: %s\n",string);	// dedicated servers exit
	
	if (cls.demonum != -1)
		CL_NextDemo ();
	else
		CL_Disconnect ();

	longjmp (host_abortserver, 1);
}

/*
================
Host_Error

This shuts down both the client and server
================
*/
void Host_Error (char *error, ...)
{
	va_list		argptr;
	char		string[1024];
	static	qboolean inerror = false;
	
	if (inerror)
		Sys_Error ("Host_Error: recursively entered");
	inerror = true;

#ifdef NQ_NATIVE_3DFX_ENGINE
	Host_ReportNativeLifecycle ("error frame abort",
			R_NativeEngineAbortFrame ());
#endif
	
	SCR_EndLoadingPlaque ();		// reenable screen updates

	va_start (argptr,error);
	vsprintf (string,error,argptr);
	va_end (argptr);
	Con_Printf ("Host_Error: %s\n",string);
	
	if (sv.active)
		Host_ShutdownServer (false);

	if (cls.state == ca_dedicated)
		Sys_Error ("Host_Error: %s\n",string);	// dedicated servers exit

	CL_Disconnect ();
	cls.demonum = -1;

	inerror = false;

	longjmp (host_abortserver, 1);
}

/*
================
Host_FindMaxClients
================
*/
void	Host_FindMaxClients (void)
{
	int		i;

	svs.maxclients = 1;
		
	i = COM_CheckParm ("-dedicated");
	if (i)
	{
		cls.state = ca_dedicated;
		if (i != (com_argc - 1))
		{
			svs.maxclients = Q_atoi (com_argv[i+1]);
		}
		else
			svs.maxclients = 8;
	}
	else
		cls.state = ca_disconnected;

	i = COM_CheckParm ("-listen");
	if (i)
	{
		if (cls.state == ca_dedicated)
			Sys_Error ("Only one of -dedicated or -listen can be specified");
		if (i != (com_argc - 1))
			svs.maxclients = Q_atoi (com_argv[i+1]);
		else
			svs.maxclients = 8;
	}
	if (svs.maxclients < 1)
		svs.maxclients = 8;
	else if (svs.maxclients > MAX_SCOREBOARD)
		svs.maxclients = MAX_SCOREBOARD;

	svs.maxclientslimit = svs.maxclients;
	if (svs.maxclientslimit < 4)
		svs.maxclientslimit = 4;
	svs.clients = Hunk_AllocName (svs.maxclientslimit*sizeof(client_t), "clients");

	if (svs.maxclients > 1)
		Cvar_SetValue ("deathmatch", 1.0);
	else
		Cvar_SetValue ("deathmatch", 0.0);
}


/*
=======================
Host_InitLocal
======================
*/
void Host_InitLocal (void)
{
	Host_InitCommands ();
	
	Cvar_RegisterVariable (&host_framerate);
	Cvar_RegisterVariable (&host_speeds);

	Cvar_RegisterVariable (&sys_ticrate);
	Cvar_RegisterVariable (&serverprofile);

	Cvar_RegisterVariable (&fraglimit);
	Cvar_RegisterVariable (&timelimit);
	Cvar_RegisterVariable (&teamplay);
	Cvar_RegisterVariable (&samelevel);
	Cvar_RegisterVariable (&noexit);
	Cvar_RegisterVariable (&skill);
	Cvar_RegisterVariable (&developer);
	Cvar_RegisterVariable (&deathmatch);
	Cvar_RegisterVariable (&coop);

	Cvar_RegisterVariable (&pausable);

	Cvar_RegisterVariable (&temp1);

	Host_FindMaxClients ();
	
	host_time = 1.0;		// so a think at time 0 won't get called
}


/*
===============
Host_WriteConfiguration

Writes key bindings and archived cvars to config.cfg
===============
*/
void Host_WriteConfiguration (void)
{
	FILE	*f;

// dedicated servers initialize the host but don't parse and set the
// config.cfg cvars
	if (host_initialized & !isDedicated)
	{
		f = fopen (va("%s/config.cfg",com_gamedir), "w");
		if (!f)
		{
			Con_Printf ("Couldn't write config.cfg.\n");
			return;
		}
		
		Key_WriteBindings (f);
		Cvar_WriteVariables (f);

		fclose (f);
	}
}


/*
=================
SV_ClientPrintf

Sends text across to be displayed 
FIXME: make this just a stuffed echo?
=================
*/
void SV_ClientPrintf (char *fmt, ...)
{
	va_list		argptr;
	char		string[1024];
	
	va_start (argptr,fmt);
	vsprintf (string, fmt,argptr);
	va_end (argptr);
	
	MSG_WriteByte (&host_client->message, svc_print);
	MSG_WriteString (&host_client->message, string);
}

/*
=================
SV_BroadcastPrintf

Sends text to all active clients
=================
*/
void SV_BroadcastPrintf (char *fmt, ...)
{
	va_list		argptr;
	char		string[1024];
	int			i;
	
	va_start (argptr,fmt);
	vsprintf (string, fmt,argptr);
	va_end (argptr);
	
	for (i=0 ; i<svs.maxclients ; i++)
		if (svs.clients[i].active && svs.clients[i].spawned)
		{
			MSG_WriteByte (&svs.clients[i].message, svc_print);
			MSG_WriteString (&svs.clients[i].message, string);
		}
}

/*
=================
Host_ClientCommands

Send text over to the client to be executed
=================
*/
void Host_ClientCommands (char *fmt, ...)
{
	va_list		argptr;
	char		string[1024];
	
	va_start (argptr,fmt);
	vsprintf (string, fmt,argptr);
	va_end (argptr);
	
	MSG_WriteByte (&host_client->message, svc_stufftext);
	MSG_WriteString (&host_client->message, string);
}

/*
=====================
SV_DropClient

Called when the player is getting totally kicked off the host
if (crash = true), don't bother sending signofs
=====================
*/
void SV_DropClient (qboolean crash)
{
	int		saveSelf;
	int		i;
	client_t *client;

	if (!crash)
	{
		// send any final messages (don't check for errors)
		if (NET_CanSendMessage (host_client->netconnection))
		{
			MSG_WriteByte (&host_client->message, svc_disconnect);
			NET_SendMessage (host_client->netconnection, &host_client->message);
		}
	
		if (host_client->edict && host_client->spawned)
		{
		// call the prog function for removing a client
		// this will set the body to a dead frame, among other things
			saveSelf = pr_global_struct->self;
			pr_global_struct->self = EDICT_TO_PROG(host_client->edict);
			PR_ExecuteProgram (pr_global_struct->ClientDisconnect);
			pr_global_struct->self = saveSelf;
		}

		Sys_Printf ("Client %s removed\n",host_client->name);
	}

// break the net connection
	NET_Close (host_client->netconnection);
	host_client->netconnection = NULL;

// free the client (the body stays around)
	host_client->active = false;
	host_client->name[0] = 0;
	host_client->old_frags = -999999;
	net_activeconnections--;

// send notification to all clients
	for (i=0, client = svs.clients ; i<svs.maxclients ; i++, client++)
	{
		if (!client->active)
			continue;
		MSG_WriteByte (&client->message, svc_updatename);
		MSG_WriteByte (&client->message, host_client - svs.clients);
		MSG_WriteString (&client->message, "");
		MSG_WriteByte (&client->message, svc_updatefrags);
		MSG_WriteByte (&client->message, host_client - svs.clients);
		MSG_WriteShort (&client->message, 0);
		MSG_WriteByte (&client->message, svc_updatecolors);
		MSG_WriteByte (&client->message, host_client - svs.clients);
		MSG_WriteByte (&client->message, 0);
	}
}

/*
==================
Host_ShutdownServer

This only happens at the end of a game, not between levels
==================
*/
void Host_ShutdownServer(qboolean crash)
{
	int		i;
	int		count;
	sizebuf_t	buf;
	char		message[4];
	double	start;

	if (!sv.active)
		return;

	sv.active = false;

// stop all client sounds immediately
	if (cls.state == ca_connected)
		CL_Disconnect ();

// flush any pending messages - like the score!!!
	start = Sys_FloatTime();
	do
	{
		count = 0;
		for (i=0, host_client = svs.clients ; i<svs.maxclients ; i++, host_client++)
		{
			if (host_client->active && host_client->message.cursize)
			{
				if (NET_CanSendMessage (host_client->netconnection))
				{
					NET_SendMessage(host_client->netconnection, &host_client->message);
					SZ_Clear (&host_client->message);
				}
				else
				{
					NET_GetMessage(host_client->netconnection);
					count++;
				}
			}
		}
		if ((Sys_FloatTime() - start) > 3.0)
			break;
	}
	while (count);

// make sure all the clients know we're disconnecting
	buf.data = message;
	buf.maxsize = 4;
	buf.cursize = 0;
	MSG_WriteByte(&buf, svc_disconnect);
	count = NET_SendToAll(&buf, 5);
	if (count)
		Con_Printf("Host_ShutdownServer: NET_SendToAll failed for %u clients\n", count);

	for (i=0, host_client = svs.clients ; i<svs.maxclients ; i++, host_client++)
		if (host_client->active)
			SV_DropClient(crash);

//
// clear structures
//
	memset (&sv, 0, sizeof(sv));
	memset (svs.clients, 0, svs.maxclientslimit*sizeof(client_t));
}


/*
================
Host_ClearMemory

This clears all the memory used by both the client and server, but does
not reinitialize anything.
================
*/
void Host_ClearMemory (void)
{
#ifdef NQ_NATIVE_3DFX_ENGINE
	Host_ReportNativeLifecycle ("map release",
			R_NativeEngineReleaseMap ());
#endif
	PF_ClearCheckClientLeafCache ();
	Con_DPrintf ("Clearing memory\n");
	D_FlushCaches ();
	Mod_ClearAll ();
	if (host_hunklevel)
		Hunk_FreeToLowMark (host_hunklevel);

	cls.signon = 0;
	memset (&sv, 0, sizeof(sv));
	memset (&cl, 0, sizeof(cl));
}


//============================================================================


/*
===================
Host_FilterTime

Returns false if the time is too short to run a frame
===================
*/
qboolean Host_FilterTime (float time)
{
#ifdef BENCH486
	/* An exactly representable 1/16-second tick from the first host frame.
	 * This mode is never a speed measurement and is absent from game builds. */
	if (bench486_parity_clock)
		time = 0.0625f;
#endif
	realtime += time;
	#ifdef BENCH486
	/* Reproducible live-server workload from the first frame. Preserve real
	 * elapsed time; only simulation delta and startup throttle change. */
	if (bench486_gameplay_clock)
	{
		oldrealtime = realtime;
		host_frametime = 0.0625f;
		return true;
	}
	#endif

	if (!cls.timedemo && realtime - oldrealtime < 1.0/72.0)
		return false;		// framerate is too high

	host_frametime = realtime - oldrealtime;
	oldrealtime = realtime;

	if (host_framerate.value > 0)
		host_frametime = host_framerate.value;
	else
	{	// don't allow really long or short frames
		if (host_frametime > 0.1)
			host_frametime = 0.1;
		if (host_frametime < 0.001)
			host_frametime = 0.001;
	}
	
	return true;
}


/*
===================
Host_GetConsoleCommands

Add them exactly as if they had been typed at the console
===================
*/
void Host_GetConsoleCommands (void)
{
	char	*cmd;

	while (1)
	{
		cmd = Sys_ConsoleInput ();
		if (!cmd)
			break;
		Cbuf_AddText (cmd);
	}
}


/*
==================
Host_ServerFrame

==================
*/
#ifdef FPS_20

void _Host_ServerFrame (void)
{
// run the world state	
	pr_global_struct->frametime = host_frametime;

// read client messages
	BENCH486_PROFILE_ENTER (BENCH486_PROFILE_SERVER_CLIENTS);
	SV_RunClients ();
	BENCH486_PROFILE_LEAVE ();
	
// move things around and think
// always pause in single player if in console or menus
	if (!sv.paused && (svs.maxclients > 1 || key_dest == key_game) )
	{
		BENCH486_PROFILE_ENTER (BENCH486_PROFILE_SERVER_PHYSICS);
		SV_Physics ();
		BENCH486_PROFILE_LEAVE ();
	}
}

void Host_ServerFrame (void)
{
	float	save_host_frametime;
	float	temp_host_frametime;

// run the world state	
	pr_global_struct->frametime = host_frametime;

// set the time and clear the general datagram
	SV_ClearDatagram ();
	
// check for new clients
	SV_CheckForNewClients ();

	temp_host_frametime = save_host_frametime = host_frametime;
	while(temp_host_frametime > (1.0/72.0))
	{
		if (temp_host_frametime > 0.05)
			host_frametime = 0.05;
		else
			host_frametime = temp_host_frametime;
		temp_host_frametime -= host_frametime;
		_Host_ServerFrame ();
	}
	host_frametime = save_host_frametime;

// send all messages to the clients
	BENCH486_PROFILE_ENTER (BENCH486_PROFILE_SERVER_MESSAGES);
	SV_SendClientMessages ();
	BENCH486_PROFILE_LEAVE ();
}

#else

void Host_ServerFrame (void)
{
// run the world state	
	pr_global_struct->frametime = host_frametime;

// set the time and clear the general datagram
	SV_ClearDatagram ();
	
// check for new clients
	SV_CheckForNewClients ();

// read client messages
	BENCH486_PROFILE_ENTER (BENCH486_PROFILE_SERVER_CLIENTS);
	SV_RunClients ();
	BENCH486_PROFILE_LEAVE ();
	
// move things around and think
// always pause in single player if in console or menus
	if (!sv.paused && (svs.maxclients > 1 || key_dest == key_game) )
	{
		BENCH486_PROFILE_ENTER (BENCH486_PROFILE_SERVER_PHYSICS);
		SV_Physics ();
		BENCH486_PROFILE_LEAVE ();
	}

// send all messages to the clients
	BENCH486_PROFILE_ENTER (BENCH486_PROFILE_SERVER_MESSAGES);
	SV_SendClientMessages ();
	BENCH486_PROFILE_LEAVE ();
}

#endif


/*
==================
Host_Frame

Runs all active servers
==================
*/
void _Host_Frame (float time)
{
	static double		time1 = 0;
	static double		time2 = 0;
	static double		time3 = 0;
	#if defined(BENCH486) && defined(ASM486_SCREEN_CENTER_STRING)
	static unsigned		bench486_trace_host_frame_count;
	static qboolean	bench486_trace_host_frames_started;
	static unsigned		bench486_trace_filter_attempt_count;
	unsigned		bench486_trace_host_frame_index;
	qboolean		bench486_trace_this_host_frame;
	unsigned		bench486_trace_filter_attempt_index;
	qboolean		bench486_trace_this_filter_attempt;
	#endif
	int			pass1, pass2, pass3;
#ifdef PROFILE486
	double			bench486_frame_start;
#endif
	#if defined(BENCH486) && defined(ASM486_SCREEN_CENTER_STRING)
	bench486_trace_this_filter_attempt = false;
	bench486_trace_filter_attempt_index = 0;
	if (bench486_screen_center_trace_active &&
			(cls.demoplayback || cls.timedemo) &&
			bench486_trace_filter_attempt_count < 12)
	{
		bench486_trace_filter_attempt_count++;
		bench486_trace_filter_attempt_index = bench486_trace_filter_attempt_count;
		bench486_trace_this_filter_attempt = true;
		Bench486ScreenCenterTraceGlyph (18, bench486_trace_filter_attempt_index,
				cls.demoplayback, cls.timedemo);
	}
	#endif

	if (setjmp (host_abortserver) )
		return;			// something bad happened, or the server disconnected

// keep the random time dependent
	rand ();
	
// decide the simulation time
	if (!Host_FilterTime (time))
	{
		#if defined(BENCH486) && defined(ASM486_SCREEN_CENTER_STRING)
		if (bench486_trace_this_filter_attempt)
			Bench486ScreenCenterTraceGlyph (19, bench486_trace_filter_attempt_index,
					cls.demoplayback, cls.timedemo);
		#endif
		return;			// don't run too fast, or packets will flood out
	}
	#if defined(BENCH486) && defined(ASM486_SCREEN_CENTER_STRING)
	if (bench486_trace_this_filter_attempt)
		Bench486ScreenCenterTraceGlyph (20, bench486_trace_filter_attempt_index,
				cls.demoplayback, cls.timedemo);
	#endif

	#if defined(BENCH486) && defined(ASM486_SCREEN_CENTER_STRING)
	bench486_trace_this_host_frame = false;
	bench486_trace_host_frame_index = 0;
	if (bench486_screen_center_trace_active &&
			(bench486_trace_host_frames_started || cls.demoplayback || cls.timedemo) &&
			bench486_trace_host_frame_count < 12)
	{
		bench486_trace_host_frames_started = true;
		bench486_trace_host_frame_count++;
		bench486_trace_host_frame_index = bench486_trace_host_frame_count;
		bench486_trace_this_host_frame = true;
		Bench486ScreenCenterTraceGlyph (14, bench486_trace_host_frame_index,
				cls.demoplayback, cls.timedemo);
	}
	#endif

#ifdef BENCH486
	Bench486GameplayFrameStart ();
	Bench486TimedemoFrameStart ();
#endif

#ifdef PROFILE486
	if (bench486_profile_frame_active)
		Bench486ProfileClipVertexFrameStart ();
	bench486_frame_start = Sys_FloatTime ();
#endif
	BENCH486_PROFILE_ENTER (BENCH486_PROFILE_FRAME);
		
// get new key events
	BENCH486_PROFILE_ENTER (BENCH486_PROFILE_INPUT);
	Sys_SendKeyEvents ();

// allow mice or other external controllers to add commands
	IN_Commands ();

// process console commands
	Cbuf_Execute ();
	#if defined(BENCH486) && defined(ASM486_SCREEN_CENTER_STRING)
	if (!bench486_trace_this_host_frame &&
			bench486_screen_center_trace_active &&
			(cls.demoplayback || cls.timedemo) &&
			bench486_trace_host_frame_count < 12)
	{
		bench486_trace_host_frames_started = true;
		bench486_trace_host_frame_count++;
		bench486_trace_host_frame_index = bench486_trace_host_frame_count;
		bench486_trace_this_host_frame = true;
	}
	if (bench486_trace_this_host_frame)
		Bench486ScreenCenterTraceGlyph (21, bench486_trace_host_frame_index,
				cls.demoplayback, cls.timedemo);
	#endif

	NET_Poll();
	BENCH486_PROFILE_LEAVE ();

// if running the server locally, make intentions now
	BENCH486_PROFILE_ENTER (BENCH486_PROFILE_GAME);
	if (sv.active)
		CL_SendCmd ();
	
//-------------------
//
// server operations
//
//-------------------

// check for commands typed to the host
	Host_GetConsoleCommands ();
	
	if (sv.active)
	{
		BENCH486_PROFILE_ENTER (BENCH486_PROFILE_SERVER);
		Host_ServerFrame ();
		BENCH486_PROFILE_LEAVE ();
	}

//-------------------
//
// client operations
//
//-------------------

// if running the server remotely, send intentions now after
// the incoming messages have been read
	if (!sv.active)
		CL_SendCmd ();

	host_time += host_frametime;

// fetch results from server
	if (cls.state == ca_connected)
	{
		BENCH486_PROFILE_ENTER (BENCH486_PROFILE_CLIENT_READ);
		CL_ReadFromServer ();
		BENCH486_PROFILE_LEAVE ();
	}
	#if defined(BENCH486) && defined(ASM486_SCREEN_CENTER_STRING)
	if (bench486_trace_this_host_frame)
		Bench486ScreenCenterTraceGlyph (22, bench486_trace_host_frame_index,
				cls.demoplayback, cls.timedemo);
	#endif
	BENCH486_PROFILE_LEAVE ();

// update video
	if (host_speeds.value)
		time1 = Sys_FloatTime ();
	#if defined(BENCH486) && defined(ASM486_SCREEN_CENTER_STRING)
	if (bench486_trace_this_host_frame)
		Bench486ScreenCenterTraceGlyph (15, bench486_trace_host_frame_index,
				cls.demoplayback, cls.timedemo);
	#endif
		
	BENCH486_PROFILE_ENTER (BENCH486_PROFILE_SCREEN);
	SCR_UpdateScreen ();
	#if defined(BENCH486) && defined(ASM486_SCREEN_CENTER_STRING)
	if (bench486_trace_this_host_frame)
		Bench486ScreenCenterTraceGlyph (16, bench486_trace_host_frame_index,
				cls.demoplayback, cls.timedemo);
	#endif
	BENCH486_PROFILE_LEAVE ();

#ifdef BENCH486
	if (cls.timedemo)
		Bench486TimedemoFrameChecksumRecord ();
	#if defined(ASM486_SCREEN_CENTER_STRING)
	if (bench486_trace_this_host_frame)
		Bench486ScreenCenterTraceGlyph (17, bench486_trace_host_frame_index,
				cls.demoplayback, cls.timedemo);
	#endif
#endif

	if (host_speeds.value)
		time2 = Sys_FloatTime ();
		
// update audio
	BENCH486_PROFILE_ENTER (BENCH486_PROFILE_AUDIO);
#ifdef PROFILE486
	if (bench486_profile_frame_active)
		bench486_sound_update_calls++;
#endif
	BENCH486_PROFILE_ENTER (BENCH486_PROFILE_SOUND_SPATIAL);
	if (cls.signon == SIGNONS)
	{
		S_Update (r_origin, vpn, vright, vup);
		CL_DecayLights ();
	}
	else
		S_Update (vec3_origin, vec3_origin, vec3_origin, vec3_origin);
	BENCH486_PROFILE_LEAVE ();
	
	BENCH486_PROFILE_ENTER (BENCH486_PROFILE_CD_AUDIO);
	CDAudio_Update();
	BENCH486_PROFILE_LEAVE ();
	BENCH486_PROFILE_LEAVE ();

	if (host_speeds.value)
	{
		pass1 = (time1 - time3)*1000;
		time3 = Sys_FloatTime ();
		pass2 = (time2 - time1)*1000;
		pass3 = (time3 - time2)*1000;
		Con_Printf ("%3i tot %3i server %3i gfx %3i snd\n",
					pass1+pass2+pass3, pass1, pass2, pass3);
	}

#ifdef PROFILE486
	BENCH486_PROFILE_LEAVE ();
	if (bench486_profile_frame_active || bench486_profile_coarse_active)
	{
		bench486_frame_seconds += Sys_FloatTime () - bench486_frame_start;
		bench486_profile_frames++;
	}
#endif

#ifdef BENCH486
	Bench486TimedemoFrameEnd ();
	Bench486GameplayFrameEnd ();
#endif
	
	host_framecount++;
}

void Host_Frame (float time)
{
	double	time1, time2;
	static double	timetotal;
	static int		timecount;
	int		i, c, m;

	if (!serverprofile.value)
	{
		_Host_Frame (time);
		return;
	}
	
	time1 = Sys_FloatTime ();
	_Host_Frame (time);
	time2 = Sys_FloatTime ();	
	
	timetotal += time2 - time1;
	timecount++;
	
	if (timecount < 1000)
		return;

	m = timetotal*1000/timecount;
	timecount = 0;
	timetotal = 0;
	c = 0;
	for (i=0 ; i<svs.maxclients ; i++)
	{
		if (svs.clients[i].active)
			c++;
	}

	Con_Printf ("serverprofile: %2i clients %2i msec\n",  c,  m);
}

//============================================================================


extern int vcrFile;
#define	VCR_SIGNATURE	0x56435231
// "VCR1"

void Host_InitVCR (quakeparms_t *parms)
{
	int		i, len, n;
	char	*p;
	
	if (COM_CheckParm("-playback"))
	{
		if (com_argc != 2)
			Sys_Error("No other parameters allowed with -playback\n");

		Sys_FileOpenRead("quake.vcr", &vcrFile);
		if (vcrFile == -1)
			Sys_Error("playback file not found\n");

		Sys_FileRead (vcrFile, &i, sizeof(int));
		if (i != VCR_SIGNATURE)
			Sys_Error("Invalid signature in vcr file\n");

		Sys_FileRead (vcrFile, &com_argc, sizeof(int));
		com_argv = malloc(com_argc * sizeof(char *));
		com_argv[0] = parms->argv[0];
		for (i = 0; i < com_argc; i++)
		{
			Sys_FileRead (vcrFile, &len, sizeof(int));
			p = malloc(len);
			Sys_FileRead (vcrFile, p, len);
			com_argv[i+1] = p;
		}
		com_argc++; /* add one for arg[0] */
		parms->argc = com_argc;
		parms->argv = com_argv;
	}

	if ( (n = COM_CheckParm("-record")) != 0)
	{
		vcrFile = Sys_FileOpenWrite("quake.vcr");

		i = VCR_SIGNATURE;
		Sys_FileWrite(vcrFile, &i, sizeof(int));
		i = com_argc - 1;
		Sys_FileWrite(vcrFile, &i, sizeof(int));
		for (i = 1; i < com_argc; i++)
		{
			if (i == n)
			{
				len = 10;
				Sys_FileWrite(vcrFile, &len, sizeof(int));
				Sys_FileWrite(vcrFile, "-playback", len);
				continue;
			}
			len = Q_strlen(com_argv[i]) + 1;
			Sys_FileWrite(vcrFile, &len, sizeof(int));
			Sys_FileWrite(vcrFile, com_argv[i], len);
		}
	}
	
}

/*
====================
Host_Init
====================
*/
/* Native 3dfx is built as a separate opt-in product. Software executables keep
 * rejecting an explicit hardware request rather than silently ignoring it.
 */
typedef enum {
	HOST_RENDERER_DEFAULT,
	HOST_RENDERER_AUTO,
	HOST_RENDERER_SOFTWARE,
	HOST_RENDERER_NATIVE_3DFX
} host_renderer_request_t;

static host_renderer_request_t Host_CheckRendererRequest (void)
{
	char *request = NULL;
	int i;

	for (i = 1; i < com_argc; ++i)
	{
		if (!Q_strncasecmp (com_argv[i], "-renderer=", 10))
			Sys_Error ("Use -renderer followed by auto, software or glide");
		if (Q_strcasecmp (com_argv[i], "-renderer"))
			continue;
		if (request)
			Sys_Error ("Specify -renderer only once");
		if (i + 1 >= com_argc || !com_argv[i+1][0] ||
			com_argv[i+1][0] == '-' || com_argv[i+1][0] == '+')
			Sys_Error ("Missing -renderer value: use auto, software or glide");
		request = com_argv[++i];
	}
	if (!request)
		return HOST_RENDERER_DEFAULT;
	if (!Q_strcasecmp (request, "glide"))
	{
#ifdef NQ_NATIVE_3DFX_ENGINE
		return HOST_RENDERER_NATIVE_3DFX;
#else
		Sys_Error ("Requested Glide renderer is unavailable in this software executable");
#endif
	}
	if (!Q_strcasecmp (request, "auto"))
		return HOST_RENDERER_AUTO;
	if (!Q_strcasecmp (request, "software"))
		return HOST_RENDERER_SOFTWARE;
	Sys_Error ("Unknown -renderer value: use auto, software or glide");
	return HOST_RENDERER_DEFAULT;
}

void Host_Init (quakeparms_t *parms)
{
	host_renderer_request_t renderer_request;

	if (standard_quake)
		minimum_memory = MINIMUM_MEMORY;
	else
		minimum_memory = MINIMUM_MEMORY_LEVELPAK;

	if (COM_CheckParm ("-minmemory"))
		parms->memsize = minimum_memory;

	host_parms = *parms;

	if (parms->memsize < minimum_memory)
		Sys_Error ("Engine memory block too small: have %d bytes, need %d "
				"bytes for %s game data",
				parms->memsize, minimum_memory,
				standard_quake ? "standard" : "registered-data");

	com_argc = parms->argc;
	com_argv = parms->argv;

#ifdef BENCH486
	bench486_parity_clock = COM_CheckParm ("-parityclock") != 0;
	bench486_gameplay_clock = COM_CheckParm ("-gamebench") != 0;
	if (bench486_parity_clock &&
			(!COM_CheckParm ("-framechecksums") || !COM_CheckParm ("-timedemoexit")))
		Sys_Error ("-parityclock requires -framechecksums and -timedemoexit");
#endif

	Memory_Init (parms->membase, parms->memsize);
	Cbuf_Init ();
	Cmd_Init ();	
	V_Init ();
	Chase_Init ();
	Host_InitVCR (parms);
	renderer_request = Host_CheckRendererRequest ();
	COM_Init (parms->basedir);
	Host_InitLocal ();
	W_LoadWadFile ("gfx.wad");
	Key_Init ();
#if defined(BENCH486) && defined(ASM486_SCREEN_CENTER_STRING)
	Con_Init ();
	bench486_screen_center_trace_active =
			COM_CheckParm ("-benchcentercalltrace") != 0;
	if (bench486_screen_center_trace_active)
		Con_Printf ("screen-center call trace armed\n");
#else
	Con_Init ();
#endif
	if (renderer_request)
	{
		if (cls.state == ca_dedicated)
			Con_Printf ("Renderer: disabled (dedicated server)\n");
		else if (renderer_request == HOST_RENDERER_AUTO)
			Con_Printf ("Renderer: software (auto; hardware renderer unavailable)\n");
		else if (renderer_request == HOST_RENDERER_SOFTWARE)
			Con_Printf ("Renderer: software (requested)\n");
		else if (renderer_request == HOST_RENDERER_NATIVE_3DFX)
			Con_Printf ("Renderer: Glide SST-1 requested\n");
	}
	M_Init ();	
	PR_Init ();
	Mod_Init ();
	NET_Init ();
	SV_Init ();

	Con_Printf ("%s\n%s\n", nitroquake_version, nitroquake_build);
	Con_Printf ("Exe: "__TIME__" "__DATE__"\n");
	Con_Printf ("%4.1f megabyte heap\n",parms->memsize/ (1024*1024.0));
	
	R_InitTextures ();		// needed even for dedicated servers
 
	if (cls.state != ca_dedicated)
	{
		host_basepal = (byte *)COM_LoadHunkFile ("gfx/palette.lmp");
		if (!host_basepal)
			Sys_Error ("Couldn't load gfx/palette.lmp");
		host_colormap = (byte *)COM_LoadHunkFile ("gfx/colormap.lmp");
		if (!host_colormap)
			Sys_Error ("Couldn't load gfx/colormap.lmp");

		IN_Init ();
		VID_Init (host_basepal);

		Draw_Init ();
		SCR_Init ();
		R_Init ();
		/* Register outside the frame-control assembly override: its generated
		 * R_Init implementation predates this capture-only diagnostic. */
		Cmd_AddCommand ("r_viewdiag", R_PrintViewDiag);
		S_Init ();
		CDAudio_Init ();
		Sbar_Init ();
		CL_Init ();

#ifdef NQ_NATIVE_3DFX_ENGINE
		if (renderer_request == HOST_RENDERER_NATIVE_3DFX)
		{
			r_native_life_result_t native_start = R_NativeFrameStart ();
			if (native_start != R_NATIVE_LIFE_OK)
				Con_Printf ("Renderer: Glide SST-1 unavailable (%d); using software renderer\n",
						(int)native_start);
			else
				Con_Printf ("Renderer: Glide SST-1 textured BSP path (Gouraud)\n");
		}
#endif
	}

	Cbuf_InsertText ("meminfo\nexec quake.rc\n");

	Hunk_AllocName (0, "-HOST_HUNKLEVEL-");
	host_hunklevel = Hunk_LowMark ();

	host_initialized = true;
	
	Sys_Printf ("========Quake Initialized=========\n");	
}


/*
===============
Host_Shutdown

FIXME: this is a callback from Sys_Quit and Sys_Error.  It would be better
to run quit through here before the final handoff to the sys code.
===============
*/
void Host_Shutdown(void)
{
	static qboolean isdown = false;
	
	if (isdown)
	{
		printf ("recursive shutdown\n");
		return;
	}
	isdown = true;

// keep Con_Printf from trying to update the screen
	scr_disabled_for_loading = true;

#ifdef NQ_NATIVE_3DFX_ENGINE
	Host_ReportNativeLifecycle ("shutdown",
			R_NativeEngineShutdown ());
#endif

	Host_WriteConfiguration (); 

	CDAudio_Shutdown ();
	NET_Shutdown ();
	S_Shutdown();
	IN_Shutdown ();

	if (cls.state != ca_dedicated)
	{
		VID_Shutdown();
	}
}

