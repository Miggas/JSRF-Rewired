/* tools/pads_test -- host/pads.c with controllers that SDL makes up: what each control becomes, ports kept
   as controllers come and go, rumble passed on */
#include <SDL.h>
#include <stdarg.h>
#include <stdio.h>
#include "../../host/pads.h"

static int s_bad, s_checks;
#define CHECK(x) do { s_checks++; if (!(x)) { s_bad++; printf("line %d: %s\n", __LINE__, #x); } } while (0)
void port_log(const char *fmt, ...) { va_list a; va_start(a, fmt); vprintf(fmt, a); va_end(a); }

static unsigned s_low, s_high;
static int SDLCALL rumble(void *u, Uint16 low, Uint16 high) { (void)u; s_low = low; s_high = high; return 0; }

static int make(const char *name, Uint16 vendor, Uint16 product, SDL_Joystick **j)
{
	SDL_VirtualJoystickDesc d;
	int i;
	SDL_zero(d);
	d.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
	d.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
	d.naxes = SDL_CONTROLLER_AXIS_MAX; d.nbuttons = SDL_CONTROLLER_BUTTON_MAX;
	d.vendor_id = vendor; d.product_id = product; d.name = name; d.Rumble = rumble;
	i = SDL_JoystickAttachVirtualEx(&d);
	{       /* laid out as SDL's own driver has a Sony one, the touchpad with it */
		char guid[64], map[512];
		SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(i), guid, sizeof guid);
		SDL_snprintf(map, sizeof map, "%s,%s,a:b0,b:b1,x:b2,y:b3,back:b4,guide:b5,start:b6,leftstick:b7,rightstick:b8,leftshoulder:b9,"
			"rightshoulder:b10,dpup:b11,dpdown:b12,dpleft:b13,dpright:b14,touchpad:b20,leftx:a0,lefty:a1,rightx:a2,righty:a3,"
			"lefttrigger:a4,righttrigger:a5,", guid, name);
		SDL_GameControllerAddMapping(map);
	}
	*j = SDL_JoystickOpen(i);
	SDL_JoystickSetVirtualAxis(*j, SDL_CONTROLLER_AXIS_TRIGGERLEFT, -32768);
	SDL_JoystickSetVirtualAxis(*j, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, -32768);
	return i;
}
static void later(void) { Pad p; SDL_Delay(1050); pads_read(0, &p); }

int main(void)
{
	static const struct { int button; unsigned bit; } kIs[] = {
		{ SDL_CONTROLLER_BUTTON_A, 0x1000 }, { SDL_CONTROLLER_BUTTON_B, 0x2000 }, { SDL_CONTROLLER_BUTTON_X, 0x4000 }, { SDL_CONTROLLER_BUTTON_Y, 0x8000 },
		{ SDL_CONTROLLER_BUTTON_BACK, 0x20 }, { SDL_CONTROLLER_BUTTON_START, 0x10 }, { SDL_CONTROLLER_BUTTON_TOUCHPAD, 0x20 },
		{ SDL_CONTROLLER_BUTTON_LEFTSHOULDER, 0x100 }, { SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, 0x200 },
		{ SDL_CONTROLLER_BUTTON_LEFTSTICK, 0x40 }, { SDL_CONTROLLER_BUTTON_RIGHTSTICK, 0x80 },
		{ SDL_CONTROLLER_BUTTON_DPAD_UP, 1 }, { SDL_CONTROLLER_BUTTON_DPAD_DOWN, 2 }, { SDL_CONTROLLER_BUTTON_DPAD_LEFT, 4 }, { SDL_CONTROLLER_BUTTON_DPAD_RIGHT, 8 },
		{ SDL_CONTROLLER_BUTTON_GUIDE, 0 },
	};
	SDL_Joystick *a, *b, *c;
	Pad p;
	unsigned i;
	int ia;
	CHECK(!pads_read(0, &p) && !pads_read(9, &p));
	ia = make("DualSense Wireless Controller", 0x054c, 0x0ce6, &a);
	later();
	CHECK(pads_read(0, &p) && !pads_read(1, &p));
	pads_read(0, &p);
	CHECK(p.buttons == 0 && p.lt == 0 && p.rt == 0 && !p.lx && !p.ly);
	for (i = 0; i < sizeof kIs / sizeof kIs[0]; i++) {
		SDL_JoystickSetVirtualButton(a, kIs[i].button, 1);
		SDL_Delay(2);
		pads_read(0, &p);
		CHECK(p.buttons == kIs[i].bit);   /* at once, with nobody taking the window's events */
		SDL_JoystickSetVirtualButton(a, kIs[i].button, 0);
	}
	SDL_JoystickSetVirtualAxis(a, SDL_CONTROLLER_AXIS_LEFTY, -32768);
	SDL_JoystickSetVirtualAxis(a, SDL_CONTROLLER_AXIS_RIGHTX, 20000);
	SDL_JoystickSetVirtualAxis(a, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 32767);
	SDL_Delay(2);
	pads_read(0, &p);
	CHECK(p.ly == 32767 && p.rx == 20000 && p.rt == 255 && p.lt == 0);
	pads_rumble(0, 1000, 65535);
	CHECK(s_low == 1000 && s_high == 65535);
	pads_rumble(0, 0, 0);
	CHECK(s_low == 0 && s_high == 0);
	make("Nintendo Switch Pro Controller", 0x057e, 0x2009, &b);
	later();
	CHECK(pads_read(0, &p) && pads_read(1, &p));
	SDL_JoystickSetVirtualButton(b, SDL_CONTROLLER_BUTTON_A, 1);
	SDL_Delay(2);
	pads_read(1, &p);
	CHECK(p.buttons == 0x1000);           /* the lower one is A, whatever is written on it */
	SDL_JoystickDetachVirtual(ia);
	later();
	CHECK(!pads_read(0, &p) && pads_read(1, &p));   /* the second stays the second */
	make("PS4 Controller", 0x054c, 0x09cc, &c);
	later();
	CHECK(pads_read(0, &p) && pads_read(1, &p) && !pads_read(2, &p));
	printf("%d checks, %d bad\n", s_checks, s_bad);
	return s_bad != 0;
}
