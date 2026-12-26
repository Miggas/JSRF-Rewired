/* JSRF Rewired (port only): the trigger zones (PortZones.cpp): drawn, and which a player is in. */
#ifndef PORTZONES_HPP
#define PORTZONES_HPP
#ifdef JSRF_PORT
#include <xtl.h>
class CPlayer;
void PortDrawZones();
unsigned PortZonesAt(const D3DVECTOR * place);
unsigned PortGatesCrossed(CPlayer * player);
#endif
#endif
