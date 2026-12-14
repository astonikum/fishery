#include "social.h"
#include "esp_random.h"
#include "bootloader_random.h"
#include "esp_timer.h"
#include "mbedtls/gcm.h"
#include "mbedtls/sha256.h"
#include <stdio.h>
#include <string.h>
#ifndef FISH_QEMU
#include "update.h"
#include "lwip/sockets.h"
#endif

// The account secret authorizes login. Only its public fingerprint is used
// as UUID/avatar seed. Friend channels never receive the account secret.
typedef struct { uint8_t id[16], key[16]; } Contact;
typedef struct {
    uint32_t version, boot, friends;
    Contact contacts[1 + SOCIAL_FRIENDS];
} Profile;
typedef struct {
    uint8_t device[16];
    uint32_t boot, revision;
} Stamp;
typedef struct {
    Stamp stamp;
    FishCatalog catalog;
} Cache;
typedef struct {
    uint8_t account[16];
    Stamp stamp;
    uint8_t count;
    Fish fish[FISH_MAX];
} Snapshot;
typedef struct {
    uint8_t channel[8], iv[12], tag[16], data[sizeof(Snapshot)];
} Message;

static nvs_handle_t store;
static FishSocial view;
static Profile profile;
static FishBook *guide;
static Stamp stamps[SOCIAL_DEVICES], local;
static bool cache_enabled, linked;
static uint8_t portal[16], new_secret[16];
static RadioPacket request, pending, answer;
static int64_t deadline, retry, next_sync, next_fragment, next_hello;
static int peer = -1, fragment, length, page, pages[1 + SOCIAL_FRIENDS];
static Message outgoing, incoming;
static uint32_t parts;
_Static_assert(sizeof(Message) <= 32 * RADIO_RECORD, "Fragment bitmap too small");
_Static_assert(SOCIAL_DEVICES <= 10, "Cache keys have one digit");

static void digest(const void *src, size_t n, uint8_t *dst, size_t size)
{
    uint8_t hash[32];
    ESP_ERROR_CHECK(mbedtls_sha256(src, n, hash, 0));
    memcpy(dst, hash, size);
}

static bool persist(const char *name, const void *value, size_t size)
{
    return nvs_set_blob(store, name, value, size) == ESP_OK && nvs_commit(store) == ESP_OK;
}

// Names are versioned separately from contact keys. A local alias is never sent.
typedef struct {
    uint32_t revision;
    char text[NICK_BYTES];
    uint8_t reserved[3];
} Nickname;
static uint32_t versions[SOCIAL_FRIENDS+1];
static int64_t visible_until[SOCIAL_FRIENDS+1];

static void load_names(void)
{
    for (int i=0; i<=view.friends; ++i) {
        char key[] = "nick0";
        key[4] += i;
        Nickname name;
        size_t size = sizeof(name);
        if (nvs_get_blob(store,key,&name,&size)==ESP_OK && size==sizeof(name) && fish_nick_valid(name.text)) {
            versions[i] = name.revision;
            memcpy(view.nick[i],name.text,NICK_BYTES);
        }
        if (!i) continue;
        memcpy(key,"alia",4);
        size = NICK_BYTES;
        char alias[NICK_BYTES];
        if (nvs_get_blob(store,key,alias,&size)==ESP_OK && size==NICK_BYTES && fish_nick_valid(alias))
            memcpy(view.alias[i],alias,NICK_BYTES);
    }
}

static bool remember_name(int owner, const Nickname *name)
{
    if (!fish_nick_valid(name->text)) return false;
    // Resolve simultaneous offline edits identically on every device.
    if (name->revision < versions[owner] || (name->revision == versions[owner] &&
        strcmp(name->text,view.nick[owner]) <= 0)) return true;
    char key[] = "nick0";
    key[4] += owner;
    if (!persist(key,name,sizeof(*name))) return false;
    versions[owner] = name->revision;
    memcpy(view.nick[owner],name->text,NICK_BYTES);
    return true;
}

bool social_rename(const NameEditor *editor)
{
    int i = editor->owner;
    if (!view.active || i < 0 || i > view.friends || !fish_nick_valid(editor->text)) return false;
    if (i) {
        char key[] = "alia0";
        key[4] += i;
        if (!persist(key,editor->text,NICK_BYTES)) return false;
        memcpy(view.alias[i],editor->text,NICK_BYTES);
    } else if (strcmp(editor->text,view.nick[0])) {
        Nickname name = {.revision=versions[0]+1};
        memcpy(name.text,editor->text,NICK_BYTES);
        if (!remember_name(0,&name)) return false;
        page = 1;
        for (int j=0; j<=view.friends; ++j) pages[j]=1;
        next_sync = 0;
    }
    return true;
}

void social_drop_cache(void)
{
    cache_enabled = false;
    for (int i = 0; i < SOCIAL_DEVICES; i++) {
        char name[] = "shoal0";
        name[5] += i;
        nvs_erase_key(store, name);
    }
    nvs_commit(store);
}

static size_t profile_bytes(unsigned friends)
{
    return offsetof(Profile,contacts) + (1 + friends) * sizeof(Contact);
}

static bool save_profile(const Profile *next)
{
    if (!persist("social1", next, profile_bytes(next->friends))) {
        social_drop_cache();
        if (!persist("social1", next, profile_bytes(next->friends))) {
            view.status = SOCIAL_ERROR;
            return false;
        }
    }
    profile = *next;
    view.active = true;
    view.friends = profile.friends;
    for (int i = 0; i <= view.friends; i++) {
        uint32_t seed;
        memcpy(&seed, profile.contacts[i].id, sizeof(seed));
        fish_avatar(&view.avatar[i], seed);
    }
    next_sync = next_hello = 0;
    return true;
}

static bool login(const uint8_t key[16])
{
    Profile next = {.version = 1, .boot = 1};
    Contact *me = next.contacts;
    memcpy(me->key, key, 16);
    digest(key, 16, me->id, 16);
    me->id[6] = (me->id[6] & 15) | 0x40;
    me->id[8] = (me->id[8] & 63) | 0x80;
    return save_profile(&next);
}

static int lookup(const uint8_t *id)
{
    for (int i = 0; i <= view.friends; i++)
        if (!memcmp(profile.contacts[i].id, id, 16)) return i;
    return -1;
}

static bool add_friend(const Contact *friend)
{
    int i = lookup(friend->id);
    if (!i) { view.status = SOCIAL_DENIED; return false; }
    Profile next = profile;
    if (i < 0) {
        if (view.friends == SOCIAL_FRIENDS) {
            view.status = SOCIAL_FULL;
            return false;
        }
        i = ++next.friends;
    } else if (!memcmp(friend->key, next.contacts[i].key, 16)) return true;
    next.contacts[i] = *friend;
    return save_profile(&next);
}

static bool valid(const Fish *items, int count)
{
    if (count > FISH_MAX) return false;
    for (int i = 0; i < count; ++i)
        if (!fish_valid(&items[i])) return false;
    return true;
}

FishSocial *social_init(nvs_handle_t flash, FishBook *book)
{
    guide = book;
    store = flash;
    size_t size = sizeof(local.device);
    if (nvs_get_blob(store, "device_uuid", local.device, &size) != ESP_OK || size != 16) return NULL;
    cache_enabled = true;
    Profile saved = {0};
    size = sizeof(saved);
    esp_err_t err = nvs_get_blob(store, "social1", &saved, &size);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        // Seed before ADC setup. A user can create an account with Wi-Fi off.
        bootloader_random_enable();
        esp_fill_random(new_secret, sizeof(new_secret));
        bootloader_random_disable();
        return &view;
    }
    if (err != ESP_OK || saved.version != 1 || saved.friends > SOCIAL_FRIENDS ||
        (size != sizeof(saved) && size != profile_bytes(saved.friends))) return NULL;
    ++saved.boot;
    if (!save_profile(&saved)) return NULL;
    load_names();
    for (int i = 0; i < SOCIAL_DEVICES; i++) {
        char name[] = "shoal0";
        name[5] += i;
        Cache entry = {0};
        size = sizeof(entry);
        if (nvs_get_blob(store, name, &entry, &size) == ESP_OK && size >= offsetof(Cache,catalog.fish) + entry.catalog.count * sizeof(Fish) &&
            entry.catalog.owner <= view.friends && valid(entry.catalog.fish, entry.catalog.count)) {
            stamps[i] = entry.stamp;
            view.catalogs[i] = entry.catalog;
        }
    }
    return &view;
}

void social_link(const uint8_t *key)
{
    linked = key != NULL;
    if (linked) memcpy(portal, key, 16);
    else memset(portal, 0, 16);
    peer = -1;
    parts = length = 0;
    next_hello = next_sync = retry = 0;
    view.prompt = false;
    answer = pending = (RadioPacket){0};
}

static void friendship(Contact *contact, const RadioPacket *p)
{
    uint8_t material[24];
    memcpy(material, portal, 16);
    memcpy(material + 16, p->id, 8);
    digest(material, sizeof(material), contact->key, 16);
    memcpy(contact->id, p->record, 16);
}

// Wrap the login secret even on the virtual serial bridge.
static bool social_gcm(bool encrypt, const uint8_t *key, const uint8_t *iv, size_t iv_len,
                  const void *in, void *out, size_t size, uint8_t *tag, size_t tag_len)
{
    static mbedtls_gcm_context ctx;
    mbedtls_gcm_init(&ctx);
    int err = mbedtls_gcm_setkey(&ctx, MBEDTLS_CIPHER_ID_AES, key, 128);
    if (!err && encrypt) err = mbedtls_gcm_crypt_and_tag(&ctx, MBEDTLS_GCM_ENCRYPT, size,
        iv, iv_len, NULL, 0, in, out, tag_len, tag);
    else if (!err) err = mbedtls_gcm_auth_decrypt(&ctx, size, iv, iv_len, NULL, 0, tag, tag_len, in, out);
    mbedtls_gcm_free(&ctx);
    return !err;
}

#include "discovery.inc"

void social_action(FishUIChange action)
{
    if (action >= FISH_UI_SEARCH) { search_action(action); return; }
    if (action == FISH_UI_CREATE) {
        if (!view.active) login(new_secret);
    } else if (action == FISH_UI_JOIN || action == FISH_UI_INVITE) {
        if (view.friends == SOCIAL_FRIENDS) { view.status = SOCIAL_FULL; return; }
        view.waiting = true;
        request = (RadioPacket){.kind = action == FISH_UI_JOIN ? 'j' : 'i'};
        esp_fill_random(request.id, 8);
        if (view.active) memcpy(request.record, profile.contacts[0].id, 16);
        deadline = esp_timer_get_time() + 60000000;
        retry = 0;
    } else if (action == FISH_UI_CANCEL) {
        view.waiting = false;
        request.kind = 'x';
        if (linked) radio_send(&request);
    } else if (view.prompt) {
        view.prompt = false;
        answer = pending;
        answer.kind = 'n';
        if (action == FISH_UI_ACCEPT) {
            if (view.invite) {
                Contact contact;
                friendship(&contact, &pending);
                if (add_friend(&contact)) {
                    answer.kind = 'a';
                    memcpy(answer.record, profile.contacts[0].id, 16);
                }
            } else if (social_gcm(true, portal, pending.id, 8, profile.contacts[0].key, answer.record,
                             16, (uint8_t *)answer.record + 16, 9)) answer.kind = 'l';
        }
        radio_send(&answer);
    }
}

static void receive_part(const RadioPacket *p);

void social_receive(const RadioPacket *p, bool can_prompt)
{
    if (!linked) return;
    if (p->kind == 's') { receive_part(p); return; }
    if (p->kind == 'h' && view.active) {
        int found = lookup((const uint8_t *)p->record);
        if (found != peer) {
            peer = found;
            length = page = next_sync = next_hello = 0;
        }
        return;
    }
    if (p->kind == 'x' && !memcmp(pending.id, p->id, 8)) view.prompt = false;
    if ((p->kind == 'j' || p->kind == 'i') && view.active && !view.waiting) {
        if (answer.kind && !memcmp(answer.id, p->id, 8)) { radio_send(&answer); return; }
        if (!can_prompt || view.prompt || view.search.active) return;
        view.invite = p->kind == 'i';
        if (view.invite && !memcmp(p->record, profile.contacts[0].id, 16)) {
            answer = *p;
            answer.kind = 'n';
            radio_send(&answer);
            return;
        }
        if (view.invite) {
            uint32_t seed;
            memcpy(&seed, p->record, 4);
            fish_avatar(&view.visitor, seed);
        }
        pending = *p;
        view.yes = false;
        view.prompt = true;
        deadline = esp_timer_get_time() + 60000000;
    } else if (view.waiting && !memcmp(request.id, p->id, 8)) {
        if (p->kind == 'n') view.status = SOCIAL_DENIED;
        else if (p->kind == 'l' && request.kind == 'j') {
            uint8_t key[16], tag[9];
            memcpy(tag, p->record + 16, 9);
            if (!social_gcm(false, portal, p->id, 8, p->record, key, 16, tag, 9)) return;
            login(key);
        } else if (p->kind == 'a' && request.kind == 'i') {
            Contact contact;
            friendship(&contact, p);
            add_friend(&contact);
        } else return;
        view.waiting = false;
    }
}

static void remember(const Snapshot *s, int owner)
{
    if (!memcmp(s->stamp.device, local.device, 16)) return;
    int slot = -1;
    for (int i = 0; i < SOCIAL_DEVICES; ++i) {
        Stamp *old = &stamps[i];
        if (!old->boot) { if (slot < 0) slot = i; continue; }
        if (view.catalogs[i].owner != owner || memcmp(old->device, s->stamp.device, 16)) continue;
        if (old->boot > s->stamp.boot || (old->boot == s->stamp.boot && old->revision >= s->stamp.revision)) return;
        slot = i;
        break;
    }
    if (slot < 0) { view.status = SOCIAL_FULL; return; }
    FishCatalog *c = &view.catalogs[slot];
    bool changed = !stamps[slot].boot || c->count != s->count ||
                   memcmp(c->fish, s->fish, sizeof(Fish) * s->count);
    stamps[slot] = s->stamp;
    if (!changed) return;
    c->owner = owner;
    c->count = s->count;
    memcpy(c->fish, s->fish, sizeof(Fish) * s->count);
    if (!cache_enabled) return;
    nvs_stats_t stats;
    // Leave room for NVS compaction, settings and a full transfer journal.
    if (nvs_get_stats("fishery", &stats) != ESP_OK || stats.free_entries < 256) {
        social_drop_cache();
        return;
    }
    char name[] = "shoal0";
    name[5] += slot;
    Cache entry = {s->stamp, *c};
    if (!persist(name, &entry, offsetof(Cache,catalog.fish) + c->count * sizeof(Fish))) social_drop_cache();
}

enum { HEADER = offsetof(Snapshot, fish), PREFIX = offsetof(Message, data), NICK = 253, GUIDE = 254, CONTACT = 255 };

static void unpack(Message *msg, int len, bool lan)
{
    if (len < PREFIX + HEADER || len > sizeof(Message)) return;
    static Snapshot s;
    for (int i = 0; i <= view.friends; ++i) {
        Contact *c = &profile.contacts[i];
        uint8_t channel[8];
        digest(c->key, 16, channel, sizeof(channel));
        if (memcmp(channel, msg->channel, sizeof(channel))) continue;
        if (!social_gcm(false, c->key, msg->iv, 12, msg->data, &s, len - PREFIX, msg->tag, 16)) return;
        int owner = lookup(s.account);
        if (owner < 0 || (i && owner != i)) return;
        // Only a verified friend channel heard directly over LAN counts.
        // Own-account relays and ESP-NOW transfers never assert proximity.
        if (lan && i && owner == i) visible_until[i] = esp_timer_get_time() + 30000000;
        if (owner == i && s.count == NICK && len == PREFIX + HEADER + sizeof(Nickname)) {
            Nickname name;
            memcpy(&name,s.fish,sizeof(name));
            if (!remember_name(owner,&name)) view.status = SOCIAL_ERROR;
        } else if (!i && !owner && s.count == GUIDE && len == PREFIX + HEADER + sizeof(FishBook)) {
            FishBook remote;
            memcpy(&remote,s.fish,sizeof(remote));
            fish_book_merge(guide,&remote);
        } else if (!i && s.count == CONTACT && len == PREFIX + HEADER + sizeof(Contact)) {
            Contact friend;
            memcpy(&friend, s.fish, sizeof(friend));
            if (lookup(friend.id) < 0) add_friend(&friend);
        } else if (len == PREFIX + HEADER + s.count * sizeof(Fish) && s.stamp.boot &&
                   valid(s.fish, s.count)) remember(&s, owner);
        return;
    }
}

// One independently authenticated message per tank. Never apply partial lists.
static void receive_part(const RadioPacket *p)
{
    static uint8_t id[8];
    int len = p->id[6] | (p->id[7] << 8);
    int offset = p->solo * RADIO_RECORD;
    if (!view.active || len > sizeof(incoming) || offset >= len) return;
    if (memcmp(id, p->id, 8)) {
        memcpy(id, p->id, 8);
        parts = 0;
    }
    memcpy((uint8_t *)&incoming + offset, p->record, len - offset < RADIO_RECORD ? len - offset : RADIO_RECORD);
    parts |= 1u << p->solo;
    if (parts == (1u << ((len + RADIO_RECORD - 1) / RADIO_RECORD)) - 1) {
        unpack(&incoming, len, false);
        parts = 0;
    }
}

static int pack(const Tank *tank, int dest)
{
    static Snapshot s;
    int *cursor = linked ? &page : &pages[dest];
    int bytes = 0;
    memcpy(s.account, profile.contacts[0].id, 16);
    // Relay other tanks belonging to this account. Only own devices get contacts.
    for (;;) {
        int n = (*cursor)++;
        if (!n) {
            s.stamp = local;
            s.count = tank->count;
            bytes = s.count * sizeof(Fish);
            memcpy(s.fish, tank->items, bytes);
            break;
        }
        if (n == 1 && versions[0]) {
            Nickname name = {.revision=versions[0]};
            memcpy(name.text,view.nick[0],NICK_BYTES);
            s.stamp = local;
            s.count = NICK;
            bytes = sizeof(name);
            memcpy(s.fish,&name,bytes);
            break;
        }
        if (--n == 0) continue;
        if (n <= SOCIAL_DEVICES) {
            FishCatalog *c = &view.catalogs[n - 1];
            if (!stamps[n - 1].boot || (dest && c->owner)) continue;
            memcpy(s.account, profile.contacts[c->owner].id, 16);
            s.stamp = stamps[n - 1];
            s.count = c->count;
            bytes = s.count * sizeof(Fish);
            memcpy(s.fish, c->fish, bytes);
            break;
        }
        if (!dest && n - SOCIAL_DEVICES <= view.friends) {
            s.count = CONTACT;
            bytes = sizeof(Contact);
            memcpy(s.fish, &profile.contacts[n - SOCIAL_DEVICES], bytes);
            break;
        }
        *cursor = 0;
        if (!dest) {
            _Static_assert(sizeof(FishBook) <= sizeof(s.fish), "Guide fits encrypted payload");
            s.stamp = local;
            s.count = GUIDE;
            bytes = sizeof(*guide);
            memcpy(s.fish,guide,bytes);
            break;
        }
    }
    Contact *c = &profile.contacts[dest];
    digest(c->key, 16, outgoing.channel, 8);
    esp_fill_random(outgoing.iv, 12);
    if (!social_gcm(true, c->key, outgoing.iv, 12, &s, outgoing.data, HEADER + bytes, outgoing.tag, 16)) return 0;
    return PREFIX + HEADER + bytes;
}

static int route;
#ifdef FISH_QEMU
// The Mac relays opaque datagrams only between guests advertising LAN support.
void social_lan_receive(const uint8_t *bytes, size_t size)
{
    if (!view.active || linked || size > sizeof(incoming)) return;
    if (search_receive(bytes,size)) return;
    memcpy(&incoming, bytes, size);
    unpack(&incoming, size, true);
}

static void lan_poll(int64_t now, const Tank *tank)
{
    if (linked) return;
    bool discovery = (view.search.active || search.repeat_until) && now >= search.next;
    if (!discovery && now < next_sync) return;
    int len = discovery ? (int)sizeof(search.tx) : pack(tank, route);
    if (len) {
        static char line[8 + 2 * sizeof(Message)] = "LAN TX ";
        const char *hex = "0123456789abcdef";
        const uint8_t *data = discovery ? (const uint8_t *)&search.tx : (const uint8_t *)&outgoing;
        for (int i = 0; i < len; ++i) {
            line[7 + i * 2] = hex[data[i] >> 4];
            line[8 + i * 2] = hex[data[i] & 15];
        }
        line[7 + 2 * len] = 0;
        puts(line);
        if (discovery) { search.next=now+800000; return; }
    }
    route = (route + 1) % (1 + view.friends);
    next_sync = now + 1500000;
}
#else
static void lan_poll(int64_t now, const Tank *tank)
{
    static int fd = -1;
    static const struct sockaddr_in local_addr = {.sin_family = AF_INET, .sin_port = PP_HTONS(37921)};
    static const struct sockaddr_in broadcast = {.sin_family = AF_INET, .sin_port = PP_HTONS(37921),
                                                  .sin_addr.s_addr = INADDR_BROADCAST};
    if (linked || !update_lan_available()) {
        if (fd >= 0) close(fd);
        fd = -1;
        return;
    }
    if (fd < 0) {
        if (now < next_sync) return;
        next_sync = now + 3000000;
        fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        int on = 1;
        if (fd < 0) return;
        if (setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on)) ||
            bind(fd, (const struct sockaddr *)&local_addr, sizeof(local_addr)) ||
            fcntl(fd, F_SETFL, O_NONBLOCK)) {
            close(fd);
            fd = -1;
            return;
        }
    }
    for (int i = 0; i < 3; i++) {
        int n = recv(fd, &incoming, sizeof(incoming), MSG_DONTWAIT);
        if (n <= 0) break;
        if (!search_receive((const uint8_t *)&incoming,n)) unpack(&incoming, n, true);
    }
    if ((view.search.active || search.repeat_until) && now >= search.next) {
        sendto(fd,&search.tx,sizeof(search.tx),0,(const struct sockaddr *)&broadcast,sizeof(broadcast));
        search.next=now+800000;
    }
    if (now < next_sync) return;
    int len = pack(tank, route);
    if (len) sendto(fd, &outgoing, len, 0, (const struct sockaddr *)&broadcast, sizeof(broadcast));
    route = (route + 1) % (1 + view.friends);
    next_sync = now + 1500000;
}
#endif

void social_poll(int64_t now, const Tank *tank)
{
    if ((view.prompt || view.waiting) && now >= deadline) {
        if (view.prompt) social_action(FISH_UI_DECLINE);
        else social_action(FISH_UI_CANCEL);
        view.status = SOCIAL_TIMEOUT;
    }
    if (linked && view.waiting && now >= retry) {
        radio_send(&request);
        retry = now + 800000;
    }
    if (!view.active) return;
    static Fish previous[FISH_MAX];
    static int count = -1;
    if (count != tank->count || memcmp(previous, tank->items, count * sizeof(Fish))) {
        count = tank->count;
        memcpy(previous, tank->items, count * sizeof(Fish));
        local.boot = profile.boot;
        ++local.revision;
        memset(pages, 0, sizeof(pages));
        page = next_sync = 0;
    }
    search_poll(now);
    view.search.available = !linked;
#ifndef FISH_QEMU
    view.search.available &= update_lan_available();
#endif
    lan_poll(now, tank);
    for (int i=1;i<=view.friends;++i)
        view.nearby[i] = now < visible_until[i];
    if (!linked || view.waiting || view.prompt) return;
    if (now >= next_hello) {
        RadioPacket hello = {.kind = 'h'};
        memcpy(hello.record, profile.contacts[0].id, 16);
        radio_send(&hello);
        next_hello = now + 2000000;
        return;
    }
    if (peer < 0 || now < next_fragment) return;
    if (!length && now >= next_sync) {
        length = pack(tank, peer);
        fragment = 0;
        next_sync = now + 1800000;
    }
    if (!length) return;
    RadioPacket p = {.kind = 's', .solo = fragment};
    memcpy(p.id, outgoing.iv, 6);
    p.id[6] = length;
    p.id[7] = length >> 8;
    int offset = fragment * RADIO_RECORD;
    memcpy(p.record, (uint8_t *)&outgoing + offset, length - offset < RADIO_RECORD ? length - offset : RADIO_RECORD);
    if (radio_send(&p) && ++fragment * RADIO_RECORD >= length) length = 0;
    next_fragment = now + 65000;
}
