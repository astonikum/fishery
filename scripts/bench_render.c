// Run with the same compiler flags before and after a change. The optional
// output file contains the exact RGB565 frames for byte-for-byte comparison.
#include "aquarium.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

int main(int argc, char **argv)
{
    FILE *dump = argc > 1 ? fopen(argv[1],"wb") : NULL;
    assert(argc <= 1 || dump);
    static uint16_t pixels[240*320];
    Tank tank = {0};
    for (int i=0;i<FISH_MAX;++i) {
        fish_generate_design(&tank.items[i], 4001 + i * 121, i % FISH_SPECIES);
        tank.items[i].genome[4] = i % FISH_COLORWAY_COUNT;
    }
    for (int i=0;i<DECOR_SLOTS;++i) tank.slots[i] = i+1;
    FishUI ui = fish_ui_init(FISH_EN);
    ui.frame = fish_frame_create();
    assert(ui.frame);
    const int populations[] = {6,16,32};
    for (int panel=0;panel<fish_panel_count();++panel) {
        FishPanel p=fish_panel(panel);
        for (int band=16;band<=64;band*=4) for (int n=0;n<3;++n) {
            tank.count=populations[n];
            clock_t elapsed=0;
            enum { FRAMES=100 };
            for (int f=0;f<FRAMES;++f) {
                double t=14.0+f/24.0;
                ui.clock=(FishClock){.hour=490002,.night=f>=FRAMES/2};
                FishPassage pass={.index=1,.side=1,.center=15,.start=14,.row=.48,.start_y=-1};
                clock_t start=clock();
                for(int y=0;y<p.height;y+=band) {
                    int rows=p.height-y<band?p.height-y:band;
                    fish_ui_render_passage(&ui,&tank,p.width,p.height,y,rows,t,t,81,"test",
                                           f%5==1?&pass:NULL,pixels+y*p.width);
                }
                elapsed+=clock()-start;
                if(dump && f%4==0) assert(fwrite(pixels,2,p.width*p.height,dump)==(size_t)p.width*p.height);
            }
            printf("%dx%d %d %d %.2f\n",p.width,p.height,band,tank.count,elapsed*1e6/(CLOCKS_PER_SEC*FRAMES));
        }
    }
    free(ui.frame);
    if (dump) fclose(dump);
}
