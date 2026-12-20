/* host.h - run the game on a background thread and let a window (Android, SDL, ...) look at it. */
#ifndef MXT_HOST_H
#define MXT_HOST_H
#include <stdint.h>
/* Start the game. exe_path = the user's MANXTT.EXE (its folder holds DATA etc). 0 = started. */
int  mxt_host_start(const char *exe_path);
void mxt_host_stop(void);
/* 1 while the game thread is alive; reason (may be NULL) gets the stop text after it ended. */
int  mxt_host_running(char *reason, int reason_len);
/* Copy the current picture into out: out[0]=width, out[1]=height, then width*height ARGB pixels.
 * out needs 2 + 1024*768 uint32_t. Returns the frame counter, or 0 if there is no picture yet. */
uint32_t mxt_host_frame(uint32_t *out);
/* Keyboard from the UI: scan = DirectInput scancode (Enter 1c, Esc 01, Z 2c, ...). */
void mxt_host_key(int scan, int down);
/* Virtual mouse from the UI. x,y = position in game pixels (0..639, 0..479). Each call first slams the cursor
 * to the top-left corner and then moves it to x,y, so it can never drift. button 0 = left. */
void mxt_host_mouse_move(int x, int y);
void mxt_host_mouse_button(int button, int down);
/* 1 while a race is on screen (so the UI can show pedals) */
int mxt_host_racing(void);
/* audio: mix `frames` stereo S16 frames (44100 Hz) of whatever the game is playing; called from the platform audio thread */
void mxt_audio_mix(int16_t *out, uint32_t frames);
uint32_t mxt_audio_plays(void);
int  mxt_audio_active(void);
/* joystick API (WinMM joyGetPosEx) for the game: on=0 reports "unplugged"; x,y,z = 0..65535 (32767 = centre), buttons = bit mask */
void mxt_host_joy(int on, int x, int y, int z, uint32_t buttons);
/* Infinite Time on/off (freezes the race clock); applied at the next game frame */
void mxt_host_infinite_time(int on);
/* frame limiter: 0 = off, else frames per second at every Flip */
void mxt_host_fps_cap(int fps);
/* start a 12 s profile window (the PROF button) */
void mxt_host_prof(void);
#endif
