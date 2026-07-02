#include "front.h"
#include <pthread.h>

int main() {
    // Initialize the frontend
    initFrontend();
    
    // Get the music
    struct directory* OGDir = getMusic("Mp3", 0);
    struct directory* dir = OGDir;
    
    // Back button stuff
    struct list* backList = list_create();
    int goBack = 0;
    
    // Tag button stuff
    int addedTags = 0;
    int* tagsAdded = &addedTags;
    
    // Run the frontend
    while (!WindowShouldClose()) {
        // Run frontend
        struct directory* newDir = mainFrontend(dir, goBack, tagsAdded);
        
        if (newDir == 0) {
            // If the back button got pushed
            if (list_getNumElements(backList) > 0) {
                dir = list_pop(backList);
                if (list_getNumElements(backList) == 0) {
                    goBack = 0;
                }
            }
        } else if (*tagsAdded) {
            // If the add metadata button got pushed
            mainFrontend(NULL, goBack, tagsAdded);
            freeDirectory(OGDir);
            list_free(backList);
            backList = list_create();
            OGDir = getMusic("Mp3", 1);
            dir = OGDir;
            *tagsAdded = 0;
            goBack = 0;
            mainFrontend(OGDir, goBack, tagsAdded);
        } else if (newDir != dir) {
            // If a directory button got pushed
            list_insert(backList, dir);
            dir = newDir;
            goBack = 1;
        }
    }
    
    // Cleanup
    list_free(backList);
    freeDirectory(OGDir);
    
    freeSDLShit();
    TTF_Quit();
    SDL_Quit();
    
    return 0;
}