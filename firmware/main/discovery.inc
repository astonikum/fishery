// Only the explicit Wi-Fi search screen advertises a public profile. The
// discovery datagram is separate from both account login and catalog sync.
#include "mbedtls/ecdh.h"
#include "mbedtls/md.h"
#include "mbedtls/platform_util.h"
#include "mbedtls/constant_time.h"

typedef struct {
    uint8_t id[16], public_key[33]; // TLS length byte + X25519 public key
    char nick[NICK_BYTES];
} Beacon;
typedef struct {
    uint8_t magic[4];
    Beacon sender;
    uint8_t proof[16];
} SearchPacket;

static struct {
    mbedtls_ecdh_context dh;
    SearchPacket tx;
    Beacon peers[SOCIAL_FRIENDS];
    int64_t seen[SOCIAL_FRIENDS], until, next, repeat_until;
    uint8_t expected[16], proof[16];
    Contact contact;
} search;

static int search_random(void *ctx, unsigned char *out, size_t n)
{
    (void)ctx;
    esp_fill_random(out,n);
    return 0;
}

static void search_stop(void)
{
    mbedtls_ecdh_free(&search.dh);
    mbedtls_platform_zeroize(&search,sizeof(search));
    view.search = (FishSearch){0};
}

static void search_start(void)
{
    if (!view.active || view.waiting || view.prompt) return;
    if (view.friends >= SOCIAL_FRIENDS) { view.status = SOCIAL_FULL; return; }
    search_stop();
    mbedtls_ecdh_init(&search.dh);
    Beacon *me = &search.tx.sender;
    size_t n = 0;
    if (mbedtls_ecdh_setup(&search.dh,MBEDTLS_ECP_DP_CURVE25519) ||
        mbedtls_ecdh_make_public(&search.dh,&n,me->public_key,sizeof(me->public_key),search_random,NULL) ||
        n != sizeof(me->public_key)) {
        search_stop();
        view.status = SOCIAL_ERROR;
        return;
    }
    memcpy(search.tx.magic,"FSW1",4);
    memcpy(me->id,profile.contacts[0].id,16);
    snprintf(me->nick,sizeof(me->nick),"%s",view.nick[0]);
    view.search.active = true;
    search.until = esp_timer_get_time()+90000000;
}

static void search_select(void)
{
    FishSearch *s = &view.search;
    if (!s->active || s->index >= s->count || s->review) return;
    Beacon *other = &search.peers[s->index], *me = &search.tx.sender;
    uint8_t secret[32], result[32];
    size_t n = 0;
    bool first = memcmp(me->id,other->id,16)<0;
    struct { Beacon a,b; uint8_t purpose; } context = {first ? *me : *other,first ? *other : *me,0};
    bool ok = !mbedtls_ecdh_read_public(&search.dh,other->public_key,sizeof(other->public_key)) &&
              !mbedtls_ecdh_calc_secret(&search.dh,&n,secret,sizeof(secret),search_random,NULL) &&
              n == sizeof(secret);
    const mbedtls_md_info_t *sha = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    // Bind both public profiles to the code, channel key and directional confirmations.
    for (int i=0;ok && i<4;i++) {
        context.purpose = i;
        ok = !mbedtls_md_hmac(sha,secret,n,(uint8_t *)&context,sizeof(context),result);
        if (!ok) break;
        if (i==0) memcpy(search.contact.key,result,16);
        else if (i==1) s->code = ((result[0]<<16)|(result[1]<<8)|result[2]) % 1000000;
        else memcpy((i==2)==first ? search.proof : search.expected,result,16);
    }
    mbedtls_platform_zeroize(secret,sizeof(secret));
    mbedtls_platform_zeroize(result,sizeof(result));
    mbedtls_ecdh_free(&search.dh);
    if (!ok) { search_stop(); view.status=SOCIAL_ERROR; return; }
    memcpy(search.contact.id,other->id,16);
    s->review=true;
    search.until=esp_timer_get_time()+60000000;
}

static void search_action(FishUIChange action)
{
    if (action==FISH_UI_SEARCH) search_start();
    else if (action==FISH_UI_SELECT_PEER) search_select();
    else if (action==FISH_UI_CONFIRM_PEER && view.search.review) {
        view.search.confirmed=true;
        memcpy(search.tx.proof,search.proof,16);
        search.next=0;
    } else search_stop();
}

static bool search_receive(const uint8_t *bytes, size_t size)
{
    if (size!=sizeof(SearchPacket) || memcmp(bytes,"FSW1",4)) return false;
    FishSearch *s=&view.search;
    if (!s->active) return true;
    SearchPacket packet;
    memcpy(&packet,bytes,sizeof(packet));
    Beacon *b=&packet.sender;
    if (lookup(b->id)>=0 || b->public_key[0]!=32 || !fish_nick_valid(b->nick)) return true;
    int64_t now=esp_timer_get_time();
    if (s->review) {
        if (memcmp(b,&search.peers[s->index],sizeof(*b))) return true;
        if (s->confirmed && !mbedtls_ct_memcmp(packet.proof,search.expected,16)) {
            if (!add_friend(&search.contact)) { search_stop(); return true; }
            // Retransmit the final proof even after leaving the search screen.
            search.repeat_until=now+10000000;
            search.next=0;
            visible_until[view.friends]=now+30000000;
            view.search=(FishSearch){0};
            view.status=SOCIAL_ADDED;
        }
        return true;
    }
    int i=0;
    while (i<s->count && memcmp(search.peers[i].id,b->id,16)) ++i;
    if (i==SOCIAL_FRIENDS) return true;
    if (i==s->count) ++s->count;
    search.peers[i]=*b;
    search.seen[i]=now;
    uint32_t seed;
    memcpy(&seed,b->id,4);
    fish_avatar(&s->avatar[i],seed);
    memcpy(s->nick[i],b->nick,NICK_BYTES);
    return true;
}

static void search_poll(int64_t now)
{
    FishSearch *s=&view.search;
    if (!s->active) {
        if (search.repeat_until && now>=search.repeat_until) search_stop();
        return;
    }
    if (now>=search.until) { search_stop(); view.status=SOCIAL_TIMEOUT; return; }
    if (s->review) return;
    for (int i=s->count-1;i>=0;--i) {
        if (now-search.seen[i]<6500000 && lookup(search.peers[i].id)<0) continue;
        int last=--s->count;
        search.peers[i]=search.peers[last];
        search.seen[i]=search.seen[last];
        s->avatar[i]=s->avatar[last];
        memcpy(s->nick[i],search.peers[i].nick,NICK_BYTES);
        if (s->index>=s->count) s->index=0;
    }
}
