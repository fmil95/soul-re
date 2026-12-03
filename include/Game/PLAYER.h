#ifndef _PLAYER_H_
#define _PLAYER_H_

#include "common.h"

void PLAYER_TurnHead(Instance *instance, short *rotx, short *rotz, GameTracker *gameTracker);
long PLAYER_OkToLookAround(Instance *instance);
void PLAYER_SetLookAround(Instance *instance);
void PLAYER_ReSetLookAround(Instance *instance);

#endif
