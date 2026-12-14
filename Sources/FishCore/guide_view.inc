static void guide_view(MenuSurface s, const FishUI *ui, const Tank *tank, int h, double now)
{
    int cx = s.width / 2, k = ui->cursor, bottom = h - (h >= 180 ? 48 : 38);
    reef(s, bottom);
    if (ui->screen == FISH_BREED) {
        header(s, word(ui,"CHOOSE MATE","ВЫБОР ПАРЫ"), 12, 1);
        if (ui->partner < 0 || ui->partner >= tank->count || ui->fish >= tank->count) return;
        for (int i = 0; i < 2; ++i) {
            const Fish *f = &tank->items[i ? ui->partner : ui->fish];
            int y = 12 + (bottom - 12) * (1 + 2*i) / 4;
            fish_draw_sprite(f, s.width, s.top, s.bottom - s.top, cx, y, min_int(132, (bottom-12)*100/112), now, s.pixels);
            if (i) {
                chevron(s, 6, y, 1, 3);
                chevron(s, s.width-6, y, -1, 3);
            }
            centered(s, cx, bottom + 2 + i*(h >= 180 ? 14 : 11), fish_name(f), 1, i ? WHITE : MUTED);
        }
        centered(s, cx, h-13, word(ui,"OK / BREED","OK / СКРЕСТИТЬ"), 1, SAND);
        scrollbar(s,h,false,ui->partner,tank->count,1);
        return;
    }
    const FishBook *book = &ui->book;
    int seen = 0, colors = 0, first = 0;
    for (int i = 0; i < FISH_SPECIES; ++i) seen += book->colors[i] != 0;
    for (int i = 0; i < FISH_COLORWAY_COUNT; ++i)
        if (book->colors[k] & (1u << i)) { if (!colors) first = i; ++colors; }
    char line[52];
    snprintf(line,sizeof(line),"%s %d/%d",word(ui,"GUIDE","РЫБОПЕДИЯ"),seen,FISH_SPECIES);
    header(s,line,12,1);
    int y = (bottom+12)/2;
    if (bottom > 30) {
        Fish f;
        fish_generate_design(&f, 1047 + k, k);
        f.genome[4] = first;
        fish_draw_sprite(&f,s.width,s.top,s.bottom-s.top,cx,y,min_int(144,(bottom-14)*100/56),now,s.pixels);
        if (!colors) {
            for (int j=max_int(12,s.top); j<min_int(bottom,s.bottom); ++j)
                for (int x=0;x<s.width;++x) {
                    uint16_t *p = s.pixels + (j-s.top)*s.width+x;
                    if (*p != PANEL) *p = BORDER;
                }
            centered(s,cx,y-3,"?",1,SAND);
        }
        chevron(s,6,y,1,3);
        chevron(s,s.width-6,y,-1,3);
    }
    snprintf(line,sizeof(line),"%02d  %s",k+1,colors ? species_name(ui,k) : "???");
    centered(s,cx,bottom+2,line,1,k>=FISH_LEGEND ? SAND : WHITE);
    if (ui->alternate) {
        for (int i=0;i<FISH_COLORWAY_COUNT;++i) {
            int x = cx + (i-7)*7-2;
            rect(s,x,bottom+(h >= 180 ? 18 : 13),5,6,(book->colors[k] & (1u<<i)) ? fish_colorway_color(k,i,0) : BORDER);
        }
        snprintf(line,sizeof(line),"%s %d/%d",word(ui,"COLORS","ОКРАСЫ"),colors,FISH_COLORWAY_COUNT);
    } else {
        if (book->grams[k]) {
            char mass[20];
            format_mass(mass,sizeof(mass),ui,book->grams[k]);
            snprintf(line,sizeof(line),"%s %s",word(ui,"BEST","РЕКОРД"),mass);
        }
        else snprintf(line,sizeof(line),"%s --",word(ui,"BEST","РЕКОРД"));
        centered(s,cx,bottom+(h >= 180 ? 18 : 13),line,1,SAGE);
        snprintf(line,sizeof(line),"%s", k==22 ? word(ui,"DAY / LEGEND","ДЕНЬ / ЛЕГЕНДА") :
            k==23 ? word(ui,"NIGHT / LEGEND","НОЧЬ / ЛЕГЕНДА") : word(ui,"OK  COLORS","OK  ОКРАСЫ"));
    }
    centered(s,cx,h-12,line,1,MUTED);
    scrollbar(s,h,false,k,FISH_SPECIES,1);
}

// A visitor is drawn from a friend's cached collection, never inserted into Tank.
static void guest_view(MenuSurface s, const FishUI *ui, int h, double now)
{
    const FishSocial *social = ui->social;
    if (h < 100 || !social || !social->active || !social->friends) return;
    double t = fmod(now, 60);
    if (t < 12 || t >= 36) return;
    unsigned visit = (unsigned)(now/60);
    for (int i = 0; i < SOCIAL_DEVICES; ++i) {
        const FishCatalog *c = &social->catalogs[(visit+i)%SOCIAL_DEVICES];
        if (!c->owner || !c->count) continue;
        int x = (int)((t-12)*(s.width+80)/24)-40, y = h/3;
        const char *name = profile_name(social,c->owner);
        int w = text_width(name,1) + 6;
        int label = y-24;
        rect(s,x-w/2,label,w,10,INK);
        centered(s,x,label+1,name,1,SAGE);
        fish_draw_sprite(&c->fish[visit%c->count],s.width,s.top,s.bottom-s.top,x,y,68,now,s.pixels);
        return;
    }
}
