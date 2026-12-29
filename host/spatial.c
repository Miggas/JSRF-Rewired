/* host/spatial.c -- a 3D sound placed for what the player listens on:

     speakers      an equal-power pan by how far to the side it is; behind, duller
     headphones    a head between the ears: the far one hears it later and duller, the near one a little
                   brighter (a sphere's shadow and the way around it); behind, both duller
     5.1 and 7.1   between the two speakers it lies between, all around the player

   On two speakers nothing can come from behind; the duller tone is the cue the Xbox's own filters gave, only
   far weaker (they took most of the treble of every sound with them). Straight ahead a sound is untouched, and
   as loud on each output.

   Everything glides: the direction over some 15 ms, as the game moves sounds once a frame, and gains, tones and
   delays along each block. */
#include <math.h>
#include <string.h>
#include "spatial.h"

#define RATE 48000.0f
#define PI 3.14159265f
#define FOLLOW 0.015f                  /* seconds a direction takes for 63% of the way */
#define BEHIND_SPEAKERS 0.40f          /* the treble left of a sound right behind: -8 dB */
#define BEHIND_HEADPHONES 0.50f
#define TONE_HZ 2500.0f                /* where that treble begins */
#define HEAD_RADIUS 0.0875f            /* metres */
#define SOUND_SPEED 343.0f

int spatial_channels(int output) { return output == SPATIAL_71 ? 8 : output == SPATIAL_51 ? 6 : 2; }

static float clamp(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

/* 0 to the front and the sides, up to 1 right behind */
static float behind(const float dir[3])
{
	const float b = clamp(-dir[2], 0.0f, 1.0f);
	return b * b * (3.0f - 2.0f * b);
}

/* The speakers about the player, clockwise from behind on the left: degrees to the right, and the channel
   (SDL's order: front left, front right, centre, LFE, back left, back right, side left, side right). The
   centre has nothing of these: the front pair covers it. */
typedef struct Speaker { float angle; int channel; } Speaker;
static const Speaker ring51[] = { { -110, 4 }, { -30, 0 }, { 30, 1 }, { 110, 5 } };
static const Speaker ring71[] = { { -150, 4 }, { -90, 6 }, { -30, 0 }, { 30, 1 }, { 90, 7 }, { 150, 5 } };

static void around(int output, const float dir[3], float gain[SPATIAL_CHANNELS])
{
	const Speaker *ring = output == SPATIAL_71 ? ring71 : ring51;
	const int count = output == SPATIAL_71 ? 6 : 4;
	const float flat = sqrtf(dir[0] * dir[0] + dir[2] * dir[2]);
	const float angle = flat > 1e-6f ? atan2f(dir[0], dir[2]) * (180.0f / PI) : 0.0f;
	/* what of it is overhead, or too near to have a direction, is all around: its power shared out */
	const float pointed = clamp(flat * flat, 0.0f, 1.0f);
	float power[SPATIAL_CHANNELS] = { 0 };
	int i;
	for (i = 0; i < count; i++) {
		const Speaker a = ring[i], b = ring[(i + 1) % count];
		const float span = b.angle - a.angle + (i + 1 == count ? 360.0f : 0.0f);
		float into = angle - a.angle;
		if (into < 0.0f && i + 1 == count) into += 360.0f;
		power[a.channel] += (1.0f - pointed) / (float)count;
		if (into >= 0.0f && into < span) {
			const float t = into / span * (PI / 2);
			power[a.channel] += pointed * cosf(t) * cosf(t);
			power[b.channel] += pointed * sinf(t) * sinf(t);
		}
	}
	for (i = 0; i < SPATIAL_CHANNELS; i++) gain[i] = sqrtf(2.0f * (power[i] > 0.0f ? power[i] : 0.0f));
}

/* The treble a ball the size of a head leaves of a sound at an angle (radians) from the ear, over a sound straight
   ahead's: Brown and Duda's one-pole head shadow (1998) */
static float shadow(float angle)
{
	const float least = 0.1f, widest = 150.0f / 180.0f * PI;
	return (1.0f + least / 2) + (1.0f - least / 2) * cosf(angle / widest * PI);
}

static void ears(const float dir[3], float low[2], float high[2], float delay[2])
{
	const float back = 10.0f / 180.0f * PI;         /* the ears sit a little behind the middle */
	const float ahead = shadow(PI / 2 + back);
	const float dull = 1.0f + (BEHIND_HEADPHONES - 1.0f) * behind(dir);
	int e;
	for (e = 0; e < 2; e++) {
		const float side = e ? 1.0f : -1.0f;
		const float near = side * dir[0];               /* 1 at this ear, -1 at the other */
		const float to = acosf(clamp(near * cosf(back) - dir[2] * sinf(back), -1.0f, 1.0f));
		const float h = shadow(to) / ahead;
		const float way = asinf(clamp(-near, 0.0f, 1.0f));
		high[e] = (h > 1.0f ? powf(h, 0.3f) : h) * dull;    /* the bright side kept in hand */
		low[e] = near < 0.0f ? 1.0f + 0.25f * near : 1.0f;
		delay[e] = near < 0.0f ? HEAD_RADIUS / SOUND_SPEED * (way - near) * RATE : 0.0f;
	}
}

/* What lies above a pole's corner made `high` of what it was, what lies below `low` */
static float toned(float x, float *memory, float k, float low, float high)
{
	*memory += k * (x - *memory);
	return *memory * low + (x - *memory) * high;
}

void spatial_place(spatial_source *s, int output, const float *in, int n, const float dir[3], float level, float *out)
{
	const int channels = spatial_channels(output), fresh = s->output != output + 1;
	float gain[SPATIAL_CHANNELS] = { 0 }, low[2] = { 1, 1 }, high[2] = { 1, 1 }, delay[2] = { 0, 0 };
	float d[3];
	int i, c;
	if (n <= 0) return;
	if (fresh) memset(s, 0, sizeof *s);
	{
		const float k = fresh ? 1.0f : 1.0f - expf(-(float)n / (FOLLOW * RATE));
		for (i = 0; i < 3; i++) d[i] = s->dir[i] += k * (dir[i] - s->dir[i]);
	}

	if (output == SPATIAL_HEADPHONES) {
		gain[0] = gain[1] = 1.0f;
		ears(d, low, high, delay);
	} else if (output == SPATIAL_SPEAKERS) {
		const float t = (clamp(d[0], -1.0f, 1.0f) + 1.0f) * (PI / 4);
		gain[0] = sqrtf(2.0f) * cosf(t);
		gain[1] = sqrtf(2.0f) * sinf(t);
		high[0] = 1.0f + (BEHIND_SPEAKERS - 1.0f) * behind(d);
	} else {
		around(output, d, gain);
	}
	for (c = 0; c < channels; c++) gain[c] *= level;

	if (fresh) {
		memcpy(s->gain, gain, sizeof gain);
		memcpy(s->low, low, sizeof low);
		memcpy(s->high, high, sizeof high);
		memcpy(s->delay, delay, sizeof delay);
		s->output = output + 1;
	}
	if (output == SPATIAL_HEADPHONES) {
		static const float k = 0.1507f;             /* 1 - exp(-2 c / a / RATE): the shadow's corner, 1248 Hz */
		for (i = 0; i < n; i++) {
			const float t = (float)(i + 1) / (float)n;
			s->line[s->at & (SPATIAL_LINE - 1)] = in[i];
			for (c = 0; c < 2; c++) {
				const float late = s->delay[c] + t * (delay[c] - s->delay[c]);
				const unsigned whole = (unsigned)late;
				const float part = late - (float)whole;
				const float a = s->line[(s->at - whole) & (SPATIAL_LINE - 1)], b = s->line[(s->at - whole - 1) & (SPATIAL_LINE - 1)];
				out[2 * i + c] += (s->gain[c] + t * (gain[c] - s->gain[c]))
				                * toned(a + part * (b - a), &s->pole[c], k, s->low[c] + t * (low[c] - s->low[c]), s->high[c] + t * (high[c] - s->high[c]));
			}
			s->at++;
		}
	} else {
		const float k = 1.0f - expf(-2.0f * PI * TONE_HZ / RATE);
		for (i = 0; i < n; i++) {
			const float t = (float)(i + 1) / (float)n;
			const float x = toned(in[i], &s->pole[2], k, 1.0f, s->high[0] + t * (high[0] - s->high[0]));
			for (c = 0; c < channels; c++) out[channels * i + c] += x * (s->gain[c] + t * (gain[c] - s->gain[c]));
		}
	}
	memcpy(s->gain, gain, sizeof gain);
	memcpy(s->low, low, sizeof low);
	memcpy(s->high, high, sizeof high);
	memcpy(s->delay, delay, sizeof delay);
}
