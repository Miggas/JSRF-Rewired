/* Port only: the voice lines of a cutscene, each said to its end.

A cutscene starts its lines on set frames and says them on two streams in turn: as a line starts, the other
stream is stopped and given the line after it. A line longer than the time to the next one is cut there.
Professor K's first one in e049 (the terror drones in Hikage Street) is: 156 frames long, the next 116 after it.

A line due now waits for the one before when that has no more than kLongest left. More than that is taken as
meant, and the line starts on its frame as the game does it. The scene goes on meanwhile: the lines after it make
up the time in their pauses, and the scene's end waits for the voices by itself.
*/

#include <xtl.h>

UINT PortVoiceFrames(int which);   // CTrtADXStreamManagerXbox.cpp: how long its line is, 0 when it has ended
extern "C" void port_log(const char * fmt, ...);

static const UINT kLongest = 120;

static int s_first = -1;   // the lines due and not started yet
static int s_last;
static UINT s_waited;
static UINT s_said;        // frames since the last line started

void PortEventVoicesBegin() {
	s_first = -1;
	s_waited = 0;
	s_said = 0;
}

// Once a frame: due is the line that starts on this frame (-1: none), speaking the stream of the line
// before. Returns the line to start now, or -1.
int PortEventVoice(int event, int due, int speaking) {
	s_said++;
	if (due >= 0) {
		if (s_first < 0) s_first = due;
		s_last = due;
	}
	if (s_first < 0) return -1;

	// what is left by the count; the line has ended when its stream says so
	UINT length = PortVoiceFrames(speaking);
	if (length > 0 && length <= s_said + kLongest && s_waited < kLongest) {
		s_waited++;
		return -1;
	}
	if (s_waited > 0) port_log("cutscene: event %d, voice line %d began %u frames late, after the one before\n", event, s_first + 1, s_waited);
	s_waited = 0;
	s_said = 0;
	int line = s_first;
	s_first = s_first < s_last ? s_first + 1 : -1;
	return line;
}
