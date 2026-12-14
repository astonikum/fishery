static const char *profile_name(const FishSocial *a, int owner)
{
    if (owner && a->alias[owner][0]) return a->alias[owner];
    return a->nick[owner][0] ? a->nick[owner] : fish_name(&a->avatar[owner]);
}

enum { KEY_NUMBERS = 4, KEY_LANGUAGE, KEY_SPACE, KEY_ERASE, KEY_SAVE, KEY_CHOICES };
static const char *const letters[2][KEY_NUMBERS+1] = {
    {"ABCDEFG", "HIJKLMN", "OPQRSTU", "VWXYZ.-", "0123456789"},
    {"АБВГДЕЁЖЗ", "ИЙКЛМНОПР", "СТУФХЦЧШЩ", "ЪЫЬЭЮЯ.-", "0123456789"}
};

static int name_length(const char *text)
{
    int n = 0;
    for (; *text; ++text) if (((unsigned char)*text & 192) != 128) ++n;
    return n;
}

bool fish_nick_valid(const char name[NICK_BYTES])
{
    if (!memchr(name,0,NICK_BYTES) || name_length(name) > NICK_LIMIT) return false;
    const unsigned char *p = (const unsigned char *)name;
    while (*p) {
        unsigned c = *p++;
        if (c == 0xd0 && (*p == 0x81 || (*p >= 0x90 && *p <= 0xaf))) { ++p; continue; }
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-') continue;
        if (c == ' ' && p != (const unsigned char *)name+1 && *p && *p != ' ') continue;
        return false;
    }
    return true;
}

static void keyboard_letter(const NameEditor *e, int col, char out[3])
{
    const char *p = letters[e->russian][e->row];
    while (col--) p += (unsigned char)*p >= 128 ? 2 : 1;
    out[0] = p[0];
    out[1] = (unsigned char)*p >= 128 ? p[1] : 0;
    out[2] = 0;
}

static void edit_name(FishUI *ui, int owner)
{
    ui->editor = (NameEditor){.active=true,.owner=owner,.column=-1,.russian=ui->language==FISH_RU};
    memcpy(ui->editor.text,owner ? ui->social->alias[owner] : ui->social->nick[0],NICK_BYTES);
}

static FishUIChange keyboard_key(FishUI *ui, FishKey key)
{
    NameEditor *e = &ui->editor;
    int n = (int)strlen(e->text), step = key == FISH_LEFT ? -1 : 1;
    if (key == FISH_HOLD) {
        if (e->column >= 0) e->column = -1;
        else e->active = false;
    } else if (key != FISH_OK) {
        if (e->column < 0) e->row = (e->row + step + KEY_CHOICES) % KEY_CHOICES;
        else {
            int cols = name_length(letters[e->russian][e->row]);
            e->column = (e->column + cols + step) % cols;
        }
    } else if (e->row == KEY_SAVE) {
        if (n && e->text[n-1] == ' ') e->text[n-1] = 0;
        return FISH_UI_RENAME;
    } else if (e->row == KEY_ERASE) {
        if (n) {
            do { --n; } while (n && ((unsigned char)e->text[n] & 192) == 128);
            memset(e->text+n,0,NICK_BYTES-n);
        }
    } else if (e->row == KEY_LANGUAGE) {
        e->russian = !e->russian;
        e->row = 0;
    } else if (e->row == KEY_SPACE) {
        if (n && e->text[n-1] != ' ' && name_length(e->text)<NICK_LIMIT) {
            e->text[n]=' ';
            e->text[n+1]=0;
        }
    } else if (e->column < 0) {
        e->column = 0;
    } else {
        if (name_length(e->text)<NICK_LIMIT) {
            char letter[3];
            keyboard_letter(e,e->column,letter);
            memcpy(e->text+n,letter,strlen(letter)+1);
        }
        e->column = -1;
    }
    return FISH_UI_NAVIGATION;
}

// Lookup spans the live tank and read-only snapshots, without copying a tank onto the stack.
static int social_fish(const FishSocial *social, const Tank *tank, int owner, int index, const Fish **out)
{
    int count = owner ? 0 : tank->count;
    if (out && index < count) *out = &tank->items[index];
    for (int i = 0; i < SOCIAL_DEVICES; ++i) {
        const FishCatalog *c = &social->catalogs[i];
        if (c->owner != owner) continue;
        if (out && index >= count && index < count + c->count) *out = &c->fish[index - count];
        count += c->count;
    }
    return count;
}

static FishUIChange social_key(FishUI *ui, const Tank *tank, FishKey key, double now)
{
    FishSocial *a = ui->social;
    if (!a) {
        if (key == FISH_HOLD) enter(ui, FISH_HOME, now);
        return FISH_UI_NAVIGATION;
    }
    if (a->search.active) {
        FishSearch *s = &a->search;
        if (key == FISH_HOLD) return FISH_UI_END_SEARCH;
        if (s->confirmed || !s->count || !s->available) return FISH_UI_NAVIGATION;
        if (key == FISH_OK) return s->review ? FISH_UI_CONFIRM_PEER : FISH_UI_SELECT_PEER;
        if (!s->review) move(ui,&s->index,s->count,key == FISH_LEFT ? -1 : 1,now);
        return FISH_UI_NAVIGATION;
    }
    if (a->waiting) return key == FISH_HOLD ? FISH_UI_CANCEL : FISH_UI_NAVIGATION;
    a->status = SOCIAL_READY;
    if (ui->editor.active) return keyboard_key(ui,key);
    int step = key == FISH_LEFT ? -1 : 1;
    if (ui->alternate) {
        if (key == FISH_HOLD) ui->alternate = false;
        else if (key == FISH_OK && ui->social_owner) edit_name(ui,ui->social_owner);
        else if (key != FISH_OK)
            move(ui, &ui->social_index, social_fish(a, tank, ui->social_owner, 0, NULL), step, now);
    } else if (key == FISH_HOLD) enter(ui, FISH_HOME, now);
    else if (key != FISH_OK) move(ui, &ui->cursor, 2 + a->friends + 2*a->active, step, now);
    else if (!a->active) return ui->cursor ? FISH_UI_JOIN : FISH_UI_CREATE;
    else if (ui->cursor == 1) return FISH_UI_INVITE;
    else if (ui->cursor == a->friends + 2) return FISH_UI_SEARCH;
    else if (ui->cursor == a->friends + 3) edit_name(ui,0);
    else {
        ui->social_owner = ui->cursor ? ui->cursor - 1 : 0;
        ui->social_index = 0;
        ui->alternate = true;
    }
    return FISH_UI_NAVIGATION;
}
