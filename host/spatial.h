/* host/spatial.h -- where the 3D sounds of the mix (dsound_host.c) are heard: spatial.c. */
#ifndef PORT_SPATIAL_H
#define PORT_SPATIAL_H
#ifdef __cplusplus
extern "C" {
#endif

enum { SPATIAL_SPEAKERS, SPATIAL_HEADPHONES, SPATIAL_51, SPATIAL_71 };
#define SPATIAL_CHANNELS 8       /* at most */
#define SPATIAL_LINE 64          /* samples kept for the far ear's delay (a power of two) */

/* what a sound keeps from one block to the next; all zero for one that starts */
typedef struct spatial_source {
	int output;                      /* what it was last placed for, + 1 */
	float dir[3];                    /* its direction, followed */
	float gain[SPATIAL_CHANNELS];
	float low[2], high[2], delay[2]; /* each ear's tone (speakers: [0]) and delay */
	float pole[3];                   /* the tone filters' memory */
	float line[SPATIAL_LINE];
	unsigned at;
} spatial_source;

int spatial_channels(int output);

/* Adds n samples of a sound to out (interleaved, spatial_channels of them a frame). dir: from the listener,
   right, up and ahead, 1 long, or less for a sound so near that it has hardly a direction. level: its loudness,
   what each of two speakers gets of a sound straight ahead. */
void spatial_place(spatial_source *s, int output, const float *in, int n, const float dir[3], float level, float *out);

#ifdef __cplusplus
}
#endif
#endif
