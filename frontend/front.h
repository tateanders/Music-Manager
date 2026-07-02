#ifndef __FRONT_H
#define __FRONT_H
#include "clay.h"
#include "globals.h"
#include "data.h"
#include <stdlib.h>
#include <stdio.h>
#include "clay_renderer_SDL3.h"

/*-------------------------------------------------------------------------------------------------
    main functions
-------------------------------------------------------------------------------------------------*/

void freeSDLShit();
struct directory* mainFrontend(struct directory*, int, int*);
int windowShouldUpdate();
void initFrontend();

bool WindowShouldClose();

#endif