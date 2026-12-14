static void keyboard_view(MenuSurface s, const FishUI *ui, int h)
{
    const NameEditor *e = &ui->editor;
    int cx = s.width/2, step = min_int(25,(h-45)/6), y0 = (h-6*step)/2 + 5;
    int size = h >= 180 && s.width >= 130 ? 2 : 1;
    rect(s,0,0,s.width,h,INK);
    header(s,e->owner ? word(ui,"LOCAL ALIAS","ИМЯ У МЕНЯ") : word(ui,"MY NAME","МОЕ ИМЯ"),12,1);
    int n = name_length(e->text);
    int name_scale = text_width(e->text,size) <= s.width-4 ? size : 1;
    int y = (y0+12-7*name_scale)/2;
    if (n) centered(s,cx,y,e->text,name_scale,WHITE);
    else centered(s,cx,y,word(ui,"AUTO","АВТО"),size,MUTED);
    rect(s,cx-35,y+7*name_scale+2,70,1,BORDER);
    rect(s,cx-35,y+7*name_scale+2,70*n/NICK_LIMIT,1,SAND);
    for (int row=0; row<=KEY_NUMBERS; ++row) {
        int count = name_length(letters[e->russian][row]);
        int w = min_int(s.width/count,step);
        int top = y0+row*step;
        bool active = row==e->row;
        if (active) rect(s,1,top,s.width-2,step-1,FOCUS);
        const char *p = letters[e->russian][row];
        for (int i=0;i<count;++i) {
            bool selected = active && i==e->column;
            int x = (s.width-w*count)/2 + i*w;
            char glyph_text[3] = {0};
            int len = (unsigned char)*p>=128 ? 2 : 1;
            memcpy(glyph_text,p,len);
            p += len;
            if (selected) rect(s,x+1,top,w-1,step-1,SAND);
            centered(s,x+(w+1)/2,top+(step-7*size)/2,glyph_text,size,selected ? INK : active ? WHITE : MUTED);
        }
        if (active && e->column < 0) rect(s,0,top,2,step-1,SAND);
    }
    const char *controls[] = {e->russian ? "ABC" : "АБВ",word(ui,"SP","ПР"),"<",word(ui,"SAVE","ОК")};
    for (int i=0;i<4;++i) {
        bool selected = e->row == i+KEY_LANGUAGE;
        int w=s.width/4, top=y0+5*step;
        rect(s,i*w+1,top,w-2,step-1,selected ? SAND : PANEL);
        centered(s,i*w+w/2,top+(step-7)/2,controls[i],1,selected ? INK : i==3 ? SAGE : WHITE);
    }
    const char *hint = ui->social->status == SOCIAL_ERROR ? word(ui,"SAVE ERROR","ОШИБКА ЗАПИСИ") :
        e->column >= 0 ? word(ui,"OK / LETTER","ОК / БУКВА") :
        e->row==KEY_ERASE ? word(ui,"DELETE","СТЕРЕТЬ") : e->row==KEY_SPACE ? word(ui,"SPACE","ПРОБЕЛ") :
        e->row==KEY_SAVE ? (n ? word(ui,"SAVE","СОХРАНИТЬ") : word(ui,"RESET","СБРОСИТЬ")) :
        word(ui,"HOLD / CANCEL","УДЕРЖ. / ОТМЕНА");
    centered(s,cx,h-10,hint,1,MUTED);
}

static void prompt_label(MenuSurface s, int cy, const char *label, int scale)
{
    int cx = s.width / 2;
    if (text_width(label, scale) > s.width - 4) {
        char line[64];
        snprintf(line, sizeof(line), "%s", label);
        char *last = strchr(line, ' ');
        if (last) {
            *last++ = 0;
            if (max_int(text_width(line, scale), text_width(last, scale)) <= s.width - 4) {
                centered(s, cx, cy - 8 * scale, line, scale, WHITE);
                centered(s, cx, cy + scale, last, scale, WHITE);
                return;
            }
        }
        scale = 1;
    }
    centered(s, cx, cy - 7 * scale / 2, label, scale, WHITE);
}

static void social_prompt(MenuSurface s, const FishUI *ui, int h, double now)
{
    const FishSocial *a = ui->social;
    const Fish *avatar = a->invite ? &a->visitor : &a->avatar[0];
    const char *name = a->invite ? fish_name(avatar) : profile_name(a,0);
    const char *title = a->invite ? word(ui, "ADD FRIEND?", "ДОБАВИТЬ ДРУГА?") :
                                    word(ui, "ALLOW LOGIN?", "РАЗРЕШИТЬ ВХОД?");
    int cx = s.width / 2, scale = h >= 180 ? 2 : 1;
    bool wrap = text_width(title, scale) > s.width - 4;
    int top = (wrap ? 21 : 12) * scale, bottom = h - 41 * scale;
    reef(s, bottom);
    if (wrap) {
        rect(s, 0, 0, s.width, top, INK);
        prompt_label(s, top / 2, title, scale);
        rect(s, 0, top - 1, s.width, 1, BORDER);
    } else header(s, title, top, scale);
    int zoom = min_int(s.width * 100 / 93, (bottom - top - 4) * 100 / 56);
    fish_draw_sprite(avatar, s.width, s.top, s.bottom - s.top, cx, (top + bottom) / 2, zoom, now, s.pixels);
    rect(s, 0, bottom, s.width, 1, BORDER);
    prompt_label(s, bottom + 10 * scale, name, scale);
    for (int i = 0; i < 2; ++i)
        scaled_button(s, 16, 16, answer_art[i], scale, cx + (i ? 1 : -1) * min_int(16 * scale, s.width / 5),
                      h - 12 * scale, a->yes == (i == 0), false);
}

static void search_view(MenuSurface s, const FishUI *ui, int h, double now)
{
    const FishSearch *q = &ui->social->search;
    int cx = s.width/2, bottom = h - (q->review ? 56 : 33);
    reef(s,bottom);
    header(s,word(ui,"WI-FI SEARCH","ПОИСК WI-FI"),12,1);
    if (!q->available || !q->count) {
        wifi_icon(s,cx-9,h/2-14,2,q->available ? SAGE : MUTED);
        centered(s,cx,h/2+5,q->available ? word(ui,"SEARCHING...","ИЩЕМ ДРУЗЕЙ...") :
            word(ui,"LAN UNAVAILABLE","СЕТЬ НЕДОСТУПНА"),1,WHITE);
        centered(s,cx,h-26,q->available ? word(ui,"OPEN SEARCH ON","ОТКРОЙТЕ ПОИСК") :
            word(ui,"CHECK WI-FI","ПРОВЕРЬТЕ WI-FI"),1,MUTED);
        centered(s,cx,h-15,q->available ? word(ui,"BOTH TANKS","НА ОБОИХ ЭКРАНАХ") :
            word(ui,"CLOSE PORTAL","ЗАКРОЙТЕ ПОРТАЛ"),1,MUTED);
        return;
    }
    const Fish *avatar = &q->avatar[q->index];
    int mid=(bottom+12)/2;
    fish_draw_sprite(avatar,s.width,s.top,s.bottom-s.top,cx,mid,min_int(145,(bottom-14)*100/56),now,s.pixels);
    centered(s,cx,bottom+3,q->nick[q->index][0] ? q->nick[q->index] : fish_name(avatar),1,WHITE);
    if (q->review) {
        char code[12];
        snprintf(code,sizeof(code),"%06d",q->code);
        centered(s,cx,bottom+14,code,2,SAND);
        centered(s,cx,h-23,q->confirmed ? word(ui,"WAITING...","ОЖИДАНИЕ...") :
                 word(ui,"CODES MATCH? OK","КОДЫ СОВПАЛИ? ОК"),1,SAGE);
    } else {
        if (q->count>1) {
            chevron(s,6,mid,1,3);
            chevron(s,s.width-6,mid,-1,3);
        }
        centered(s,cx,h-19,word(ui,"OK / COMPARE CODE","ОК / СВЕРИТЬ КОД"),1,SAGE);
        scrollbar(s,h,false,q->index,q->count,1);
    }
    centered(s,cx,h-10,word(ui,"HOLD / EXIT","УДЕРЖ. / ВЫХОД"),1,MUTED);
}

static void social_view(MenuSurface s, const FishUI *ui, const Tank *tank, int h, double now)
{
    const FishSocial *a = ui->social;
    int cx = s.width / 2;
    const char *title = word(ui, "ACCOUNT", "АККАУНТ");
    const Fish *sprite = NULL;
    if (a && a->prompt) {
        social_prompt(s, ui, h, now);
        return;
    }
    if (a && a->search.active) { search_view(s,ui,h,now); return; }
    if (a && ui->editor.active) {
        keyboard_view(s,ui,h);
        return;
    }
    int bottom = h - 24;
    if (!a || a->waiting || ui->alternate) reef(s,bottom);
    if (!a) {
        centered(s, cx, h / 2, word(ui, "UNAVAILABLE", "НЕДОСТУПНО"), 1, MUTED);
    } else if (a->waiting) {
        menu_button(s, 40, 30, home_art[7], cx, h / 2 - 5, false, false);
        centered(s, cx, h - 20, word(ui, "BRING TANKS CLOSE", "СБЛИЗЬТЕ ЭКРАНЫ"), 1, WHITE);
        centered(s, cx, h - 10, word(ui, "WAITING...", "ОЖИДАНИЕ..."), 1, SAGE);
    } else if (ui->alternate) {
        title = profile_name(a,ui->social_owner);
        if (ui->social_owner) centered(s,cx,15,word(ui,"OK / LOCAL ALIAS","ОК / ИМЯ У МЕНЯ"),1,SAGE);
        int n = social_fish(a, tank, ui->social_owner, 0, NULL);
        int index = min_int(ui->social_index, n - 1);
        if (!n) centered(s, cx, h / 2, word(ui, "NO FISH", "НЕТ РЫБ"), 1, WHITE);
        else {
            social_fish(a, tank, ui->social_owner, index, &sprite);
            char pos[24];
            snprintf(pos, sizeof(pos), "%d/%d", index + 1, n);
            centered(s, cx, bottom + 3, fish_name(sprite), 1, WHITE);
            centered(s, cx, h - 11, pos, 1, SAGE);
            scrollbar(s, h, false, index, n, 1);
            if (n > 1) {
                chevron(s, 7, (12 + bottom) / 2, 1, 3);
                chevron(s, s.width - 7, (12 + bottom) / 2, -1, 3);
            }
        }
    } else {
        int n = a->friends + 2 + 2*a->active, step = h >= 180 ? 17 : 12;
        int rows = min_int(n, max_int(2, (h - 55) / step));
        int first = max_int(0, min_int(ui->cursor - rows / 2, n - rows));
        bottom = h - 13 - rows * step;
        reef(s,bottom);
        if (a->active) sprite = &a->avatar[ui->cursor > 1 && ui->cursor <= a->friends + 1 ? ui->cursor - 1 : 0];
        else menu_button(s, 40, 30, home_art[7], cx, (12 + bottom) / 2, false, false);
        for (int i = first; i < first + rows; ++i) {
            int y = bottom + (i - first) * step;
            const char *label = !a->active ? (i ? word(ui, "JOIN ACCOUNT", "ВОЙТИ") : word(ui, "NEW ACCOUNT", "СОЗДАТЬ")) :
                i == 0 ? word(ui, "MY FISH", "МОИ РЫБЫ") : i == 1 ? word(ui, "ADD FRIEND", "ДОБАВИТЬ ДРУГА") :
                i==n-2 ? word(ui,"WI-FI SEARCH","ПОИСК WI-FI") :
                i==n-1 ? word(ui,"MY NAME","МОЕ ИМЯ") : profile_name(a,i-1);
            bool selected = i == ui->cursor;
            if (selected) list_focus(s,y,step);
            text_at(s, 5, y + (step - 7) / 2, label, 1, selected || (i>=2 && i<n-2) ? WHITE : MUTED);
            if ((a->active && i==n-2) || (i>=2 && i<n-2 && a->nearby[i-1]))
                wifi_icon(s,s.width-18,y+(step-6)/2,1,SAGE);
        }
        scrollbar(s, h, true, first, n, rows);
        const char *status = a->active ? profile_name(a,0) : "";
        if (a->status == SOCIAL_ERROR) status = word(ui, "SAVE ERROR", "ОШИБКА ЗАПИСИ");
        if (a->status == SOCIAL_DENIED) status = word(ui, "DECLINED", "ОТКЛОНЕНО");
        if (a->status == SOCIAL_FULL) status = word(ui, "LIST FULL", "СПИСОК ПОЛОН");
        if (a->status == SOCIAL_ADDED) status = word(ui,"FRIEND ADDED","ДРУГ ДОБАВЛЕН");
        if (a->status == SOCIAL_TIMEOUT) status = word(ui, "TIMEOUT", "НЕТ ОТВЕТА");
        centered(s, cx, h - 10, status, 1, SAGE);
    }
    if (sprite) fish_draw_sprite(sprite, s.width, s.top, s.bottom - s.top, cx, (12 + bottom) / 2,
                                 min_int(110, (bottom - 14) * 100 / 56), now, s.pixels);
    header(s, title, 12, 1);
}
