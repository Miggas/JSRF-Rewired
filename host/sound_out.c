/* port/host/sound_out.c -- the audio device the DirectSound mixer (dsound_host.c) plays through:
   SDL's, 48 kHz, pulling dsh_mix, with the channels of the sound output chosen ([sound] output): speakers or
   headphones two, surround the device's six or eight. With no device the mix runs by the clock into scratch,
   so the game's cursors and status still move as they would. RECOMP_APU_GAIN scales the output
   (0.5 by default, as the recomp's). */
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>
#include "dsound_host.h"
#include "spatial.h"

void port_log(const char *fmt, ...);

static volatile float g_gain = 0.5f;
extern volatile LONG g_xbox_game_held;   /* the game held (the quit window): render.c */

enum { OUTPUT_AUTO, OUTPUT_SPEAKERS, OUTPUT_HEADPHONES, OUTPUT_SURROUND };   /* the setting's choices, in order */
static int s_chosen;
static volatile LONG s_output = SPATIAL_SPEAKERS;   /* what the mix is made for */
static SDL_AudioDeviceID s_dev;
static int s_channels;

static void mix(int16_t *out, uint32_t frames, int channels)
{
	const int output = (int)s_output;
	const uint32_t count = frames * (uint32_t)channels;
	uint32_t i;
	if (g_xbox_game_held || spatial_channels(output) != channels) {   /* the game held: silence, and its buffers wait where they are */
		memset(out, 0, count * sizeof *out);
		return;
	}
	dsh_mix(out, frames, output);
	if (g_gain != 1.0f)
		for (i = 0; i < count; i++) {
			float x = (float)out[i] * g_gain;
			out[i] = (int16_t)(x > 32767.0f ? 32767.0f : x < -32768.0f ? -32768.0f : x);
		}
}

/* ud: the device's channels, as it was opened */
static void SDLCALL mix_out(void *ud, Uint8 *stream, int len)
{
	const int channels = (int)(size_t)ud;
	mix((int16_t *)stream, (uint32_t)len / (2u * (uint32_t)channels), channels);
}

static double now_s(void)
{
	static LARGE_INTEGER f;
	LARGE_INTEGER c;
	if (!f.QuadPart) QueryPerformanceFrequency(&f);
	QueryPerformanceCounter(&c);
	return (double)c.QuadPart / (double)f.QuadPart;
}

static DWORD WINAPI paced(void *arg)
{
	static int16_t scratch[2 * 4800];
	double t0 = now_s();
	unsigned long long done = 0;
	(void)arg;
	for (;;) {
		Sleep(5);
		unsigned long long owed = (unsigned long long)((now_s() - t0) * 48000.0) - done;
		while (owed) {
			uint32_t n = owed > 4800u ? 4800u : (uint32_t)owed;
			mix(scratch, n, 2);
			owed -= n; done += n;
		}
	}
	return 0;
}

/* the settings menu's volume (host/settings_menu.cpp), taken by the next buffer mixed */
void port_sound_set_gain(float gain)
{
	g_gain = gain < 0.0f ? 0.0f : gain > 4.0f ? 4.0f : gain;
}

/* The channels of the system's own device, 2 when it doesn't say */
static int device_channels(void)
{
	SDL_AudioSpec spec;
	char *name = NULL;
	int n = 2;
	SDL_zero(spec);
	if (SDL_GetDefaultAudioInfo(&name, &spec, 0) == 0 && spec.channels) n = spec.channels;
	SDL_free(name);
	return n;
}

static int output_for_choice(void)
{
	if (s_chosen == OUTPUT_HEADPHONES) return SPATIAL_HEADPHONES;
	if (s_chosen != OUTPUT_SPEAKERS) {
		const int n = device_channels();
		if (n >= 8) return SPATIAL_71;
		if (n >= 6) return SPATIAL_51;
		if (s_chosen == OUTPUT_SURROUND) port_log("sound: surround asked for, but the device has %d channels: two speakers\n", n);
	}
	return SPATIAL_SPEAKERS;
}

static int open_device(int output)
{
	SDL_AudioSpec want, have;
	const int channels = spatial_channels(output);
	static const char *const names[] = { "speakers", "headphones", "5.1", "7.1" };
	SDL_zero(want);
	want.freq = 48000;
	want.format = AUDIO_S16SYS;
	want.channels = (Uint8)channels;
	want.samples = 512;
	want.callback = mix_out;
	want.userdata = (void *)(size_t)channels;
	s_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
	if (!s_dev) return 0;
	s_channels = channels;
	InterlockedExchange(&s_output, output);
	SDL_PauseAudioDevice(s_dev, 0);
	port_log("sound: mixing to the %s device for %s, %d Hz, %d-frame buffers (RECOMP_APU_GAIN %.2f)\n",
	         SDL_GetCurrentAudioDriver(), names[output], have.freq, have.samples, g_gain);
	return 1;
}

/* the settings menu's sound output: speakers and headphones change at once, surround opens the device again */
void port_sound_set_output(int chosen)
{
	int output;
	s_chosen = chosen;
	if (!s_dev) return;   /* not started yet, or no device */
	output = output_for_choice();
	if (output == (int)s_output) return;
	if (spatial_channels(output) == s_channels) {
		InterlockedExchange(&s_output, output);
		return;
	}
	SDL_CloseAudioDevice(s_dev);
	s_dev = 0;
	if (!open_device(output)) open_device(SPATIAL_SPEAKERS);
}

void port_sound_start(void)
{
	const char *e = getenv("RECOMP_APU_GAIN");
	if (e && *e) {
		g_gain = (float)atof(e);
		if (g_gain < 0.0f) g_gain = 0.0f;
		if (g_gain > 4.0f) g_gain = 4.0f;
	}
	if (SDL_WasInit(SDL_INIT_AUDIO) || SDL_InitSubSystem(SDL_INIT_AUDIO) == 0) {
		const int output = output_for_choice();
		if (open_device(output) || (output != SPATIAL_SPEAKERS && open_device(SPATIAL_SPEAKERS))) return;
	}
	{
		HANDLE t;
		port_log("sound: no audio device (%s): mixed by the clock, unheard\n", SDL_GetError());
		InterlockedExchange(&s_output, SPATIAL_SPEAKERS);
		t = CreateThread(NULL, 0, paced, NULL, 0, NULL);
		if (t) CloseHandle(t);
	}
}
