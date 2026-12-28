/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Actual poll/map functions are inserted below. Reports model named fields, not the SDK ABI. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "steam_ui.h"
#include "pw_trace.h"
int pw_trace_level;
typedef struct { int32_t nkeys; uint32_t locks,mods; uint16_t keycodes[32]; } OrbisKeyboardData;
static OrbisKeyboardData report;
static int keyboard=1,active=1,desktop_events;
static uint32_t last_vk,last_down;
static int keyboard_read(int id,OrbisKeyboardData *data) {(void)id;*data=report;return 0;}
static int pw_hw_steam_active(void) {return active;}
static int pw_hw_steam_keyboard(uint32_t vk,uint32_t mods,uint32_t locks,int down)
{return active?steam_ui_keyboard_input(vk,mods,locks,down):0;}
static int pw_hw_fps_toggle(void) {return 0;}
static void push(uint32_t type,uint32_t vk,uint32_t down,const char *source)
{(void)type;(void)source;last_vk=vk;last_down=down;desktop_events++;}

/* ACTUAL_KEYBOARD_ROUTING */

static uint16_t held[32];
static uint8_t owned[32];
static unsigned held_count;
static uint32_t mods,forwarded;
static void poll(void) {poll_keyboard(held,owned,&held_count,&mods,&forwarded);}
static void release(void) {report.nkeys=0;memset(report.keycodes,0,sizeof(report.keycodes));poll();}
static void press_key(unsigned hid,uint32_t locks,uint32_t modifiers)
{
 report.nkeys=2;report.keycodes[0]=hid;report.keycodes[1]=0;report.locks=locks;report.mods=modifiers;poll();
}
static void text_key(unsigned hid,uint32_t locks,uint32_t modifiers,uint32_t vk,uint32_t character)
{
 press_key(hid,locks,modifiers);
 /* A sentinel turns a dropped key into an assertion failure rather than a blocked test. */
 steam_ui_keyboard_input(0x0d,0,locks,1);
 struct steam_ui_keyboard_event key;
 assert(!steam_ui_wait_keyboard(STEAM_UI_CROSS,&key));assert(key.vk==vk&&key.character==character);
 assert(!steam_ui_wait_keyboard(STEAM_UI_CROSS,&key));assert(key.vk==0x0d);
 release();
}
int main(int argc,char **argv)
{
 assert(argc==2);pw_trace_level=atoi(argv[1]);steam_ui_keyboard_begin();
 for(unsigned i=0;i<9;i++)text_key(0x59+i,1,0,0x61+i,'1'+i);
 text_key(0x62,1,0,0x60,'0');text_key(0x63,1,0,0x6e,'.');
 const uint32_t op_vk[]={0x6f,0x6a,0x6d,0x6b,0x0d};const char op[]="/*-+";
 for(unsigned i=0;i<5;i++)text_key(0x54+i,1,0,op_vk[i],i<4?(uint32_t)op[i]:0);
 text_key(0x53,1,0,0x90,0);
 text_key(0x60,0,0,0x26,0); /* keypad8 -> Up with Num Lock off */
 text_key(0x59,0,0,0x23,0);text_key(0x63,0,0,0x2e,0);
 text_key(0x59,1,2,0x23,0);text_key(0x59,0,2,0x61,'1');
 text_key(4,2,0,'A','A');text_key(4,2,2,'A','a');text_key(4,0,0,'A','a');
 steam_ui_keyboard_end();
 /* Caps changed outside BP or while a game has input must not leave stale state. */
 active=0;press_key(0x39,2,0);release();assert(last_vk==0x14&&!last_down);
 active=1;steam_ui_keyboard_begin();text_key(4,2,0,'A','A');steam_ui_keyboard_end();
 active=0;press_key(0x39,0,0);release();active=1;steam_ui_keyboard_begin();text_key(4,0,0,'A','a');
 /* A release follows its press's owner, even across hide/show. */
 press_key(4,0,0);struct steam_ui_keyboard_event key;assert(!steam_ui_wait_keyboard(STEAM_UI_CROSS,&key));
 int before=desktop_events;active=0;release();assert(desktop_events==before);
 press_key(4,0,0);assert(last_vk=='A'&&last_down);active=1;release();assert(last_vk=='A'&&!last_down);
 steam_ui_keyboard_end();
 /* Num Lock changes while held must not produce a mismatched desktop key-up. */
 active=0;press_key(0x59,1,0);assert(last_vk==0x61&&last_down);report.locks=0;release();assert(last_vk==0x61&&!last_down);
 active=1;press_key(0x60,0,0);assert(steam_ui_take()==STEAM_UI_UP);release();
 puts("PASS actual USB route: keypad, Num Lock, Caps before BP/re-entry, ownership transitions, zero terminator");
 return 0;
}
