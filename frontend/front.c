#define CLAY_IMPLEMENTATION
#include "front.h"
#include "components.h"
#include <math.h>

/*-------------------------------------------------------------------------------------------------
    SDL3 stuff
-------------------------------------------------------------------------------------------------*/

typedef struct {
    SDL_Window *window;
    SDL_Renderer *renderer;
    TTF_TextEngine *textEngine;
    TTF_Font **fonts;
    int windowWidth;
    int windowHeight;
    bool shouldClose;
    float mouseX;
    float mouseY;
    bool mouseDown;
    bool mouseClicked;  // True only on the frame the button was pressed
    float scrollX;
    float scrollY;
} SDL3Context;

typedef struct {
    float x;
    float y;
} Vector2;

static SDL3Context sdl3Context = {0};

/*-------------------------------------------------------------------------------------------------
    Momentum scrolling
-------------------------------------------------------------------------------------------------*/

static float ms_lastRawX = 0.0f;
static float ms_lastRawY = 0.0f;
static uint64_t ms_lastWheelTime = 0;

// velocity in pixels per second
static float ms_velX = 0.0f;
static float ms_velY = 0.0f;

// last tick for per-frame integration (ms)
static uint64_t ms_lastTickMs = 0;

// Tunables
static const uint64_t MS_WHEEL_RESET_MS = 80;    // gap to consider new gesture
static const float MS_SCROLL_WHEEL_SCALE = 24.0f; // wheel units -> pixels
static const float MS_FRICTION = 3000.0f;        // px/s^2 deceleration
static const float MS_MIN_VELOCITY = 5.0f;       // px/s threshold to stop

// Call this from your wheel event handler: case SDL_EVENT_MOUSE_WHEEL: momentumScroll_onWheel(&event); break;
void momentumScroll_onWheel(const SDL_Event *ev) {
    uint64_t now = (uint64_t)SDL_GetTicks();

    // SDL3 wheel fields are floating point in ev->wheel.x/ev->wheel.y
    float rawX = ev->wheel.x;
    float rawY = ev->wheel.y;

    // If there's a pause since last wheel, treat as a fresh gesture
    if (ms_lastWheelTime == 0 || (now - ms_lastWheelTime) > MS_WHEEL_RESET_MS) {
        ms_lastRawX = rawX;
        ms_lastRawY = rawY;
    }

    // compute the per-event incremental wheel delta (not cumulative)
    float deltaX = rawX - ms_lastRawX;
    float deltaY = rawY - ms_lastRawY;

    // update last seen
    ms_lastRawX = rawX;
    ms_lastRawY = rawY;
    ms_lastWheelTime = now;

    // convert to pixels
    float px = deltaX * MS_SCROLL_WHEEL_SCALE;
    float py = deltaY * MS_SCROLL_WHEEL_SCALE;

    // apply immediate scroll (keeps UI responsive & uses OS momentum stream)
    // Pass a small non-zero dt (Clay may use dt internally); use frame dt fallback
    float frameDt = 1.0f / 60.0f;
    Clay_UpdateScrollContainers(true, (Clay_Vector2){ px, py }, frameDt);

    // compute a velocity (px per sec) from this delta and event spacing
    // If time since previous wheel is tiny, avoid div-by-zero; assume 1ms min
    uint64_t prevTime = ms_lastWheelTime ? ms_lastWheelTime : now;
    uint64_t eventDtMs = now - (prevTime - (uint64_t)0); // simple safe
    if (eventDtMs == 0) eventDtMs = 1;

    // velocity = px / seconds
    float vpx = px * 1000.0f / (float)eventDtMs;
    float vpy = py * 1000.0f / (float)eventDtMs;

    // We don't want to replace existing momentum abruptly for tiny deltas,
    // so blend the newly computed velocity with the existing velocity.
    const float VEL_BLEND = 0.5f; // 0..1 (higher reacts faster)
    ms_velX = ms_velX * (1.0f - VEL_BLEND) + vpx * VEL_BLEND;
    ms_velY = ms_velY * (1.0f - VEL_BLEND) + vpy * VEL_BLEND;
}

// Call this once per frame (before layout/render), it applies momentum and decays velocity.
void momentumScroll_tick(void) {
    uint64_t now = (uint64_t)SDL_GetTicks();
    if (ms_lastTickMs == 0) {
        ms_lastTickMs = now;
        return;
    }
    float dt = (now - ms_lastTickMs) / 1000.0f;
    if (dt <= 0.0f) {
        ms_lastTickMs = now;
        return;
    }
    ms_lastTickMs = now;

    // apply velocity -> pixel delta this frame
    float dx = ms_velX * dt;
    float dy = ms_velY * dt;

    // small guard: if velocity is tiny and no wheel input recently, do nothing
    if (fabsf(ms_velX) < MS_MIN_VELOCITY && fabsf(ms_velY) < MS_MIN_VELOCITY) {
        ms_velX = ms_velY = 0.0f;
        return;
    }

    // Apply the movement (Clay expects scroll deltas)
    Clay_UpdateScrollContainers(true, (Clay_Vector2){ dx, dy }, dt);

    // Apply friction to velocities: v = v - sign(v) * friction * dt
    float decel = MS_FRICTION * dt;
    if (fabsf(ms_velX) <= decel) ms_velX = 0.0f;
    else ms_velX -= (ms_velX > 0.0f ? 1.0f : -1.0f) * decel;

    if (fabsf(ms_velY) <= decel) ms_velY = 0.0f;
    else ms_velY -= (ms_velY > 0.0f ? 1.0f : -1.0f) * decel;
}

/*-------------------------------------------------------------------------------------------------
    Process SDL Events - Call this once per frame before mainFrontend
-------------------------------------------------------------------------------------------------*/

void processSDLEvents() {
    // Reset per-frame state
    sdl3Context.mouseClicked = false;
    sdl3Context.scrollX = 0;
    sdl3Context.scrollY = 0;
    
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        switch (event.type) {
            case SDL_EVENT_QUIT:
                sdl3Context.shouldClose = true;
                break;
                
            case SDL_EVENT_WINDOW_RESIZED:
                sdl3Context.windowWidth = event.window.data1;
                sdl3Context.windowHeight = event.window.data2;
                Clay_SetLayoutDimensions((Clay_Dimensions){ 
                    (float)event.window.data1, 
                    (float)event.window.data2 
                });
                break;
                
            case SDL_EVENT_MOUSE_MOTION:
                sdl3Context.mouseX = event.motion.x;
                sdl3Context.mouseY = event.motion.y;
                Clay_SetPointerState(
                    (Clay_Vector2){ event.motion.x, event.motion.y },
                    event.motion.state & SDL_BUTTON_LMASK
                );
                break;
                
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (event.button.button == SDL_BUTTON_LEFT) {
                    sdl3Context.mouseDown = true;
                    sdl3Context.mouseClicked = true;
                    Clay_SetPointerState(
                        (Clay_Vector2){ event.button.x, event.button.y },
                        true
                    );
                }
                break;
                
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (event.button.button == SDL_BUTTON_LEFT) {
                    sdl3Context.mouseDown = false;
                }
                break;
                
            case SDL_EVENT_MOUSE_WHEEL: {
                momentumScroll_onWheel(&event);
                break;
            }
        }
    }
}

/*-------------------------------------------------------------------------------------------------
    Helper functions
-------------------------------------------------------------------------------------------------*/

bool WindowShouldClose() {
    return sdl3Context.shouldClose;
}

bool IsMouseButtonPressed(int button) {
    if (button == 0) {
        return sdl3Context.mouseClicked;
    }
    return false;
}

/*-------------------------------------------------------------------------------------------------
    Error handler
-------------------------------------------------------------------------------------------------*/

void HandleClayErrors(Clay_ErrorData errorData) {
    printf("%s", errorData.errorText.chars);
}

/*-------------------------------------------------------------------------------------------------
    Text measurement for Clay
-------------------------------------------------------------------------------------------------*/

Clay_Dimensions SDL3_MeasureText(Clay_StringSlice text, Clay_TextElementConfig *config, void *userData) {
    TTF_Font **fonts = (TTF_Font **)userData;
    TTF_Font *font = fonts[config->fontId];
    
    TTF_SetFontSize(font, config->fontSize);
    
    // Create temporary null-terminated string
    char *tempStr = malloc(text.length + 1);
    memcpy(tempStr, text.chars, text.length);
    tempStr[text.length] = '\0';
    
    int width, height;
    TTF_GetStringSize(font, tempStr, text.length, &width, &height);
    free(tempStr);
    
    return (Clay_Dimensions){width, height};
}

/*-------------------------------------------------------------------------------------------------
    Free fonts
-------------------------------------------------------------------------------------------------*/

void freeSDLShit() {
    for (int i = 0; i < 4; i++) {
        if (sdl3Context.fonts[i]) {
            TTF_CloseFont(sdl3Context.fonts[i]);
        }
    }
    if (sdl3Context.textEngine) {
        TTF_DestroyRendererTextEngine(sdl3Context.textEngine);
    }
    if (sdl3Context.renderer) {
        SDL_DestroyRenderer(sdl3Context.renderer);
    }
    if (sdl3Context.window) {
        SDL_DestroyWindow(sdl3Context.window);
    }
}

/*-------------------------------------------------------------------------------------------------
    Initialize Frontend
-------------------------------------------------------------------------------------------------*/

void initFrontend() {
    // Initialize SDL3
    SDL_Init(SDL_INIT_VIDEO);
    // Initialize SDL_ttf
    TTF_Init();
    // Create window
    sdl3Context.windowWidth = 1128;
    sdl3Context.windowHeight = 705;
    sdl3Context.window = SDL_CreateWindow(
        "Music Manager",
        sdl3Context.windowWidth,
        sdl3Context.windowHeight,
        SDL_WINDOW_RESIZABLE
    );
    // Create renderer
    sdl3Context.renderer = SDL_CreateRenderer(sdl3Context.window, NULL);

    SDL_SetRenderLogicalPresentation(
        sdl3Context.renderer,
        sdl3Context.windowWidth,
        sdl3Context.windowHeight,
        SDL_LOGICAL_PRESENTATION_DISABLED
    );
    // Create text engine
    sdl3Context.textEngine = TTF_CreateRendererTextEngine(sdl3Context.renderer);
    // Initialize Clay
    uint64_t clayRequiredMemory = Clay_MinMemorySize();
    Clay_Arena clayMemory = {
        .memory = malloc(clayRequiredMemory),
        .capacity = clayRequiredMemory
    };
    Clay_Initialize(clayMemory, (Clay_Dimensions){
        .width = sdl3Context.windowWidth,
        .height = sdl3Context.windowHeight,
    }, (Clay_ErrorHandler){ HandleClayErrors });
    // Load fonts
    TTF_Font **fonts = calloc(4, sizeof(TTF_Font*));
    fonts[GOTHIC] = TTF_OpenFont("resources/SpecialGothicExpandedOne-Regular.ttf", 48);
    fonts[JAKARTA] = TTF_OpenFont("resources/PlusJakartaSans-VariableFont_wght.ttf", 48);
    fonts[PLAYFAIR] = TTF_OpenFont("resources/PlayfairDisplay-VariableFont_wght.ttf", 48);
    fonts[OSWALD] = TTF_OpenFont("resources/CoralPixels-Regular.ttf", 48);
    // Set the text measure function
    Clay_SetMeasureTextFunction(SDL3_MeasureText, fonts);

    sdl3Context.fonts = fonts;
    // return fonts;
}

/*-------------------------------------------------------------------------------------------------
    Window should update function
-------------------------------------------------------------------------------------------------*/

// int windowShouldUpdate() {
//     return IsMouseButtonDown(0) ? 1 : 0;
// }

/*-------------------------------------------------------------------------------------------------
    Main Frontend
-------------------------------------------------------------------------------------------------*/

struct directory* mainFrontend(struct directory* dir, int goBack, int* tagsAdded) {
    // Handle SDL events
    processSDLEvents();
    
    momentumScroll_tick();
    Clay_BeginLayout();
    
    // Build UI (same as before)
    CLAY(CLAY_ID("OuterContainer"), {
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
            .childGap = 10
        },
        .backgroundColor = DARKMODE
    }) {
        renderHeader(goBack);
        
        CLAY(CLAY_ID("MainRow"), {
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                .childGap = 10
            },
        }) {
            CLAY(CLAY_ID("SideBar"), {
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { .width = CLAY_SIZING_FIXED(225), .height = CLAY_SIZING_GROW(0) },
                    .padding = CLAY_PADDING_ALL(10),
                    .childGap = 10
                },
                .backgroundColor = OLDGOLD
            }) {
                renderSidebarButton(*tagsAdded);
            }
            
            CLAY(CLAY_ID("MainContent"), {
                .clip = { .vertical = true, .childOffset = Clay_GetScrollOffset() },
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                    .padding = CLAY_PADDING_ALL(10),
                    .childGap = 10,
                },
                .backgroundColor = BLUEGRAY,
            }) {
                if (dir) {
                    renderDirectory(dir);
                } else {
                    renderDirHeader2();
                }
            }
        }
    }
    
    // Handle directory button clicks
    if (dir && IsMouseButtonPressed(0) && dir->directories) {
        for (int i = 0; i < list_getNumElements(dir->directories); i++) {
            struct directory* tempDir = list_getElement(dir->directories, i);
            Clay_String dirName = buildClayString(tempDir->dirName);
            Clay_ElementId btnId = Clay__HashString(dirName, i);
            if (Clay_PointerOver(btnId)) {
                dir = tempDir;
                break;
            }
        }
    }
    
    Clay_RenderCommandArray renderCommands = Clay_EndLayout();
    
    // Render with SDL3
    SDL_SetRenderDrawColor(sdl3Context.renderer, 0, 0, 0, 255);
    SDL_RenderClear(sdl3Context.renderer);
    
    Clay_SDL3RendererData rendererData = {
        .renderer = sdl3Context.renderer,
        .textEngine = sdl3Context.textEngine,
        .fonts = sdl3Context.fonts
    };
    SDL_Clay_RenderClayCommands(&rendererData, &renderCommands);
    
    SDL_RenderPresent(sdl3Context.renderer);
    
    // Check for button presses
    if (IsMouseButtonPressed(0)) {
        Clay_ElementId bId = Clay__HashString(CLAY_STRING("Back Button Container"), 0);
        if (Clay_PointerOver(bId)) {
            return NULL;
        }
        bId = Clay__HashString(CLAY_STRING("Add Tags"), 0);
        if (Clay_PointerOver(bId)) {
            *tagsAdded = 1;
        }
    }
    
    return dir;
}