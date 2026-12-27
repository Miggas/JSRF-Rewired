/* os/linux/pad.c -- controllers on Linux, through SDL: whatever it knows as a game controller (Steam Input's
   too, the Deck's own among them), in XInput's terms. SDL reads the devices when the window's events are
   taken (render/window.c), once a frame. */
#include <SDL.h>
#include <pthread.h>
#include "../os.h"

static SDL_GameController *s_pad[4];
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;

static void look(void)                 /* once a second: ones that came, ones that went */
{
	static Uint32 next;
	static int ready;
	int i, p, n;
	if (ready && !SDL_TICKS_PASSED(SDL_GetTicks(), next))
		return;
	if (!ready) {
		SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
		if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0)
			return;
		ready = 1;
	}
	next = SDL_GetTicks() + 1000;
	for (p = 0; p < 4; p++)
		if (s_pad[p] != NULL && !SDL_GameControllerGetAttached(s_pad[p])) {
			SDL_GameControllerClose(s_pad[p]);
			s_pad[p] = NULL;
		}
	n = SDL_NumJoysticks();
	for (i = 0; i < n; i++) {
		const SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(i);
		int empty = -1;
		if (!SDL_IsGameController(i))
			continue;
		for (p = 3; p >= 0; p--) {
			if (s_pad[p] == NULL)
				empty = p;
			else if (SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(s_pad[p])) == id)
				break;
		}
		if (p < 0 && empty >= 0)
			s_pad[empty] = SDL_GameControllerOpen(i);
	}
}

static int16_t upwards(Sint16 v) { return (int16_t)(v == -32768 ? 32767 : -v); }

int os_pad_read(unsigned port, OsPad *pad)
{
	static const struct { SDL_GameControllerButton button; uint16_t bit; } kButtons[] = {
		{ SDL_CONTROLLER_BUTTON_DPAD_UP, 0x0001 }, { SDL_CONTROLLER_BUTTON_DPAD_DOWN, 0x0002 },
		{ SDL_CONTROLLER_BUTTON_DPAD_LEFT, 0x0004 }, { SDL_CONTROLLER_BUTTON_DPAD_RIGHT, 0x0008 },
		{ SDL_CONTROLLER_BUTTON_START, 0x0010 }, { SDL_CONTROLLER_BUTTON_BACK, 0x0020 },
		{ SDL_CONTROLLER_BUTTON_LEFTSTICK, 0x0040 }, { SDL_CONTROLLER_BUTTON_RIGHTSTICK, 0x0080 },
		{ SDL_CONTROLLER_BUTTON_LEFTSHOULDER, 0x0100 }, { SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, 0x0200 },
		{ SDL_CONTROLLER_BUTTON_A, 0x1000 }, { SDL_CONTROLLER_BUTTON_B, 0x2000 },
		{ SDL_CONTROLLER_BUTTON_X, 0x4000 }, { SDL_CONTROLLER_BUTTON_Y, 0x8000 },
	};
	SDL_GameController *c;
	unsigned i;
	if (port >= 4)
		return 0;
	pthread_mutex_lock(&s_lock);
	look();
	c = s_pad[port];
	SDL_memset(pad, 0, sizeof *pad);
	if (c != NULL) {
		for (i = 0; i < SDL_arraysize(kButtons); i++)
			if (SDL_GameControllerGetButton(c, kButtons[i].button))
				pad->buttons |= kButtons[i].bit;
		pad->lt = (uint8_t)(SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_TRIGGERLEFT) >> 7);
		pad->rt = (uint8_t)(SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) >> 7);
		pad->lx = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTX);
		pad->ly = upwards(SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTY));
		pad->rx = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_RIGHTX);
		pad->ry = upwards(SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_RIGHTY));
	}
	pthread_mutex_unlock(&s_lock);
	return c != NULL;
}

void os_pad_rumble(unsigned port, unsigned low, unsigned high)
{
	static unsigned was[4][2];
	static Uint32 until[4];
	if (port >= 4)
		return;
	pthread_mutex_lock(&s_lock);
	/* SDL's stops by itself: asked for again before that, and otherwise only when it changes */
	if (s_pad[port] != NULL && (low != was[port][0] || high != was[port][1] || ((low | high) && SDL_TICKS_PASSED(SDL_GetTicks(), until[port])))) {
		SDL_GameControllerRumble(s_pad[port], (Uint16)low, (Uint16)high, 1000);
		until[port] = SDL_GetTicks() + 500;
		was[port][0] = low;
		was[port][1] = high;
	}
	pthread_mutex_unlock(&s_lock);
}

const char *os_pad_kind(void) { return "SDL"; }
