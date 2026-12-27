/* host/pads.c -- the controllers, on every system, through SDL: Xbox ones (XInput's on Windows), Sony's
   DualSense and DualShock 4, Nintendo's Switch Pro and Joy-Cons, and whatever else it knows, Steam Input's
   and the Deck's own among them. One that it doesn't can be given in gamecontrollerdb.txt beside the
   program. The buttons go by their place, not their name: the lower one is the game's A on all of them. */
#include <SDL.h>
#include "pads.h"
#include "port_log.h"

static SDL_GameController *s_pad[4];
static SDL_SpinLock s_lock;            /* the game's threads and the host's own read them */

static int start(void)
{
	static int state;                  /* 1 there, -1 not */
	char *folder, db[1024];
	int n;
	if (state)
		return state > 0;
	SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
	SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");
	/* all of a Sony controller over Bluetooth too: without it, no rumble there */
	SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS4_RUMBLE, "1");
	SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5_RUMBLE, "1");
#ifdef _WIN32
	/* a thread of SDL's own hears of controllers coming and going; Xbox ones by XInput alone */
	SDL_SetHint(SDL_HINT_JOYSTICK_THREAD, "1");
	SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "0");
	SDL_SetHint("SDL_JOYSTICK_WGI", "0");
#endif
	if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0) {
		state = -1;
		port_log("controllers: none, the keyboard only (%s)\n", SDL_GetError());
		return 0;
	}
	state = 1;
	folder = SDL_GetBasePath();
	SDL_snprintf(db, sizeof db, "%sgamecontrollerdb.txt", folder ? folder : "");
	SDL_free(folder);
	n = SDL_GameControllerAddMappingsFromFile(db);
	if (n >= 0)
		port_log("controllers: %d more known from gamecontrollerdb.txt\n", n);
	return 1;
}

/* those there now: each keeps its port while it's there, a new one gets the first free */
static void look(void)
{
	static Uint32 next;
	static int before;
	int i, p, n;
	if (before && !SDL_TICKS_PASSED(SDL_GetTicks(), next))
		return;
	before = 1;
	next = SDL_GetTicks() + 1000;      /* once a second */
	for (p = 0; p < 4; p++)
		if (s_pad[p] != NULL && !SDL_GameControllerGetAttached(s_pad[p])) {
			port_log("controller %d: gone\n", p + 1);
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
		if (p >= 0 || empty < 0)
			continue;
		s_pad[empty] = SDL_GameControllerOpen(i);
		if (s_pad[empty] != NULL) {
			const char *name = SDL_GameControllerName(s_pad[empty]);
			SDL_GameControllerSetPlayerIndex(s_pad[empty], empty);   /* its lights */
			port_log("controller %d: %s (%04x:%04x, rumble %s)\n", empty + 1, name ? name : "no name",
				SDL_GameControllerGetVendor(s_pad[empty]), SDL_GameControllerGetProduct(s_pad[empty]),
				SDL_GameControllerHasRumble(s_pad[empty]) ? "yes" : "no");
		}
	}
}

static int16_t upwards(Sint16 v) { return (int16_t)(v == -32768 ? 32767 : -v); }
static uint8_t trigger(Sint16 v) { return (uint8_t)(v < 0 ? 0 : v >> 7); }

int pads_read(unsigned port, Pad *pad)
{
	static const struct { SDL_GameControllerButton button; uint16_t bit; } kButtons[] = {
		{ SDL_CONTROLLER_BUTTON_DPAD_UP, 0x0001 }, { SDL_CONTROLLER_BUTTON_DPAD_DOWN, 0x0002 },
		{ SDL_CONTROLLER_BUTTON_DPAD_LEFT, 0x0004 }, { SDL_CONTROLLER_BUTTON_DPAD_RIGHT, 0x0008 },
		{ SDL_CONTROLLER_BUTTON_START, 0x0010 }, { SDL_CONTROLLER_BUTTON_BACK, 0x0020 },
		{ SDL_CONTROLLER_BUTTON_TOUCHPAD, 0x0020 },   /* a Sony one's touchpad, pressed: Back too */
		{ SDL_CONTROLLER_BUTTON_LEFTSTICK, 0x0040 }, { SDL_CONTROLLER_BUTTON_RIGHTSTICK, 0x0080 },
		{ SDL_CONTROLLER_BUTTON_LEFTSHOULDER, 0x0100 }, { SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, 0x0200 },
		{ SDL_CONTROLLER_BUTTON_A, 0x1000 }, { SDL_CONTROLLER_BUTTON_B, 0x2000 },
		{ SDL_CONTROLLER_BUTTON_X, 0x4000 }, { SDL_CONTROLLER_BUTTON_Y, 0x8000 },
	};
	static Uint32 updated;
	SDL_GameController *c;
	unsigned i;
	SDL_memset(pad, 0, sizeof *pad);
	if (port >= 4)
		return 0;
	SDL_AtomicLock(&s_lock);
	if (!start()) {
		SDL_AtomicUnlock(&s_lock);
		return 0;
	}
	look();
	if (SDL_GetTicks() != updated) {   /* as they are now, not as at the window's last look at its events */
		SDL_GameControllerUpdate();
		updated = SDL_GetTicks();
	}
	c = s_pad[port];
	if (c != NULL) {
		for (i = 0; i < SDL_arraysize(kButtons); i++)
			if (SDL_GameControllerGetButton(c, kButtons[i].button))
				pad->buttons |= kButtons[i].bit;
		pad->lt = trigger(SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_TRIGGERLEFT));
		pad->rt = trigger(SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_TRIGGERRIGHT));
		pad->lx = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTX);
		pad->ly = upwards(SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTY));
		pad->rx = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_RIGHTX);
		pad->ry = upwards(SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_RIGHTY));
	}
	SDL_AtomicUnlock(&s_lock);
	return c != NULL;
}

void pads_rumble(unsigned port, unsigned low, unsigned high)
{
	static unsigned was[4][2];
	static Uint32 until[4];
	if (port >= 4)
		return;
	SDL_AtomicLock(&s_lock);
	/* SDL's stops by itself: asked for again before that, and otherwise only when it changes */
	if (s_pad[port] != NULL && (low != was[port][0] || high != was[port][1] || ((low | high) && SDL_TICKS_PASSED(SDL_GetTicks(), until[port])))) {
		SDL_GameControllerRumble(s_pad[port], (Uint16)low, (Uint16)high, 1000);
		until[port] = SDL_GetTicks() + 500;
		was[port][0] = low;
		was[port][1] = high;
	}
	SDL_AtomicUnlock(&s_lock);
}
