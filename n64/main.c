#include <string.h>
#include <stdint.h>
#include <libdragon.h>
#include <t3d/t3d.h>
#include <t3d/t3danim.h>
#include <t3d/t3dmath.h>
#include <t3d/t3dmodel.h>
#include <t3d/t3dskeleton.h>

#include "../shared/joybus.h"
#include "logo.h"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wswitch"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#define CUTE_C2_IMPLEMENTATION
#include "cute_c2.h"
#pragma GCC diagnostic pop

#define DEBUG_SHORTCUTS (0)

#define T3D_MODEL_SCALE (64)
#define PLAYER_SCALE (0.2f)
#define ROOM_SCALE (1.25f)
#define COIN_SCALE (6.0f)
#define BILLBOARD_YOFFSET (15.0f)

#define FB_COUNT (3)
#define MUSIC_CHANNEL (4)
#define SFX_CHANNEL (2)
#define FONT_HALODEK (2)
#define FONT_HALODEK_24 (3)
#define FONT_BILLBOARD (4)

#define SAVE_MAGIC (0xdaba0064)
#define PAYLOAD_MAGIC (0x64daba00)

#define MAX_SLOTS (4)
#define MAX_COINS (10)

// TODO Add CRC to payload ? public metadata ?

typedef struct __attribute__((packed)) {
    uint32_t magic;
    color_t color;
    float scale;
    uint32_t coins;
} payload_t;
static_assert (sizeof(payload_t) == 16, "payload_t size is invalid");

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint8_t key_id;
    union __attribute__((packed)) {
        uint8_t raw[sizeof(payload_t)];
        payload_t payload;
    };
} slot_t;

typedef struct {
    T3DModel* model;
    T3DMat4FP* mat_fp;
    rspq_block_t* dpl;
    T3DVec3 scale;
    T3DVec3 rotation;
    T3DVec3 position;
    T3DVec3 direction;
    float w;
    float h;
    float max_y;
} room_t;

typedef struct {
    T3DModel* model;
    T3DMat4FP* mat_fp;
    rspq_block_t* dpl;
    T3DVec3 scale;
    T3DVec3 rotation;
    T3DVec3 position;
    T3DVec3 direction;
    float w;
    float h;
    float max_y;
    color_t color;
    T3DSkeleton skel;
    T3DAnim anim_idle;
    T3DAnim anim_walk;
    T3DAnim anim_win;
    T3DAnim anim_lose;
    float speed;
    c2AABB bbox;
} player_t;

typedef struct {
    T3DModel* model;
    T3DMat4FP* mat_fp;
    rspq_block_t* dpl;
    T3DVec3 scale;
    T3DVec3 rotation;
    T3DVec3 position;
    T3DVec3 direction;
    float w;
    float h;
    float max_y;
    c2AABB bbox;
    bool spawned;
} coin_t;

typedef struct {
    sprite_t* boxcorner;
    sprite_t* boxedge;
    sprite_t* boxback;
    surface_t boxedgesurface;
    surface_t boxbacksurface;
    int cornersize;
} BoxSpriteDef;

typedef struct {
    float w;
    float h;
    float x;
    float y;
    BoxSpriteDef spr;
} BoxDef;


static T3DViewport viewport;
static T3DVec3 camPos = {{ 0.0f, 160.0f, 200.0f }};
static T3DVec3 camTarget = {{0, 0, 40.0f}};
static uint8_t colorAmbient[4] = {80, 80, 100, 0xFF};
static uint8_t colorDir[4]     = {0xEE, 0xAA, 0xAA, 0xFF};
static T3DVec3 lightDirVec = {{1.0f, 1.0f, 1.0f}};
static int frameIdx = 0;
static float frametime;
static float gtime;

static T3DModel* room_model;
static T3DModel* player_model;
static T3DModel* coin_model;

static sprite_t* bg_pattern;
static sprite_t* bg_gradient;
static sprite_t* baochip;
static sprite_t* coin_spr;
static sprite_t* lock_spr;
static sprite_t* arrows_spr;

static xm64player_t music;
static wav64_t sfx_blip;
static wav64_t sfx_denied;

static rdpq_font_t *font_halo_dek;
static rdpq_font_t *font_halo_dek_24;
static rdpq_font_t *fontbill;
static rdpq_textparms_t textparms = { .align = ALIGN_CENTER, .width = 320, };
static rdpq_textparms_t descparms = { .align = ALIGN_CENTER, .width = 280, .height = 120, .wrap = WRAP_WORD };

static BoxSpriteDef sprdef_slot;
static BoxDef bdef_slot;
static BoxSpriteDef sprdef_selected;
static BoxDef bdef_selected;


static slot_t save_slots[MAX_SLOTS];

// Room
static room_t room;

// Players
static player_t players[2];

// Coins
static coin_t coins[MAX_COINS];


typedef enum {
	TITLE_SCREEN = 0,
    PLAYER_1_KEYCHAIN,
    PLAYER_1_INIT_KEY,
    PLAYER_1_SELECT,
    PLAYER_1_EDIT,
    PLAYER_1_DONE,
    PLAYER_2_KEYCHAIN,
    PLAYER_2_INIT_KEY,
    PLAYER_2_SELECT,
    PLAYER_2_EDIT,
    PLAYER_2_DONE,
	SETUP_SCREEN,
	IN_GAME,
	RESULT_SCREEN
} game_state_t;

typedef struct {
    int idx;
    slot_t slot;
    uint32_t withdrawn;
    uint32_t bet;
    bool ready;
    uint32_t collected;
    bool saved;
} selected_player_t;

typedef struct {
	game_state_t game_state;
    uint8_t key_id;
    int player;
    int cursor;
    selected_player_t players[2];
    uint32_t remaining;
    uint32_t spawned;
} global_state_t;

static global_state_t global_state;


static bool slotIsEmpty(slot_t* slot) {
    return slot->key_id == 0;
}

static bool payloadIsValid(slot_t* slot) {
    return slot->payload.magic == PAYLOAD_MAGIC;
}

static bool keyIsUnique(int key_id) {
    for (int i=0; i<MAX_SLOTS; i++) {
        if (key_id == save_slots[i].key_id) {
            return false;
        }
    }
    return true;
}

static bool send_joybus_command(
    size_t send_len,
    size_t recv_len,
    const void *send_data,
    void *recv_data
)
{
    int port = JOYPAD_PORT_4;
    // Ensure the send_len and recv_len fit in the Joybus operation block
    assert((port + send_len + recv_len) < (JOYBUS_BLOCK_SIZE - 4));
    // Allocate the Joybus operation block input and output buffers
    uint8_t input[JOYBUS_BLOCK_SIZE] = {0};
    uint8_t output[JOYBUS_BLOCK_SIZE] = {0};
    // Skip commands on ports before the desired port offset
    size_t i = port;
    // Set the command metadata
    input[i++] = send_len;
    input[i++] = recv_len;
    // Copy the send_data into the input buffer
    memcpy(&input[i], send_data, send_len);
    i += send_len + recv_len;
    // Close out the Joybus operation block
    input[i] = 0xFE;
    input[sizeof(input) - 1] = 0x01;
    // Execute the Joybus operation synchronously
    joybus_exec(input, output);
    // Copy recv_data from the output buffer
    memcpy(recv_data, &output[i - recv_len], recv_len);

    return (output[port+1] & 0xc0) == 0;
}

// TODO Add random IV ?

static bool cipher(uint8_t* data/* FIXME Length always 16 ? need to split chunks ?, size_t len*/) {
    // TODO Split in blocks
    // TODO Handle padding
    uint8_t tx[17];
    tx[0] = 0xba;
    memcpy(&tx[1], data, 16);
    uint8_t rx[16];
    bool ok = send_joybus_command(17, 16, tx, rx);
    if (!ok) {
        debugf("FAILED joybus command 0x%02x\n", tx[0]);
        return false;
    } else {
        debugf("rx: 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X\n", rx[0], rx[1], rx[2], rx[3], rx[4], rx[5], rx[6], rx[7]);
        debugf("rx: 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X\n", rx[8], rx[9], rx[10], rx[11], rx[12], rx[13], rx[14], rx[15]);
        memcpy(data, rx, sizeof(rx));
        debugf("Ciphered payload: %d bytes\n", sizeof(rx));
        return true;
    }
}

static bool decipher(uint8_t* data/* FIXME Length always 16 ? need to split chunks ?, size_t len*/) {
    // Decipher
    uint8_t tx[17];
    tx[0] = 0xab;
    memcpy(&tx[1], data, 16);
    uint8_t rx[16];
    bool ok = send_joybus_command(17, 16, tx, rx);
    if (!ok) {
        debugf("FAILED joybus command 0x%02x\n", tx[0]);
        return false;
    } else {
        debugf("rx: 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X\n", rx[0], rx[1], rx[2], rx[3], rx[4], rx[5], rx[6], rx[7]);
        debugf("rx: 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X\n", rx[8], rx[9], rx[10], rx[11], rx[12], rx[13], rx[14], rx[15]);

        // TODO Move out of decipher function !!
        //return true;

        // Make sure payload is valid, otherwise this is the wrong keychain
        payload_t* payload = (payload_t*) rx;
        if (payload->magic == PAYLOAD_MAGIC) {
            memcpy(data, rx, sizeof(rx));
            debugf("Deciphered payload: %d bytes\n", sizeof(rx));
            return true;
        } else {
            debugf("Deciphered payload is NOT A VALID PAYLOAD: 0x%08lx\n", payload->magic);
            return false;
        }
    }
}

// Mock
static bool cipher_mock(uint8_t* data/* FIXME Length always 16 ? need to split chunks ?, size_t len*/) {
    for (int i=0; i<16; i++) {
        data[i] = data[i] ^ 0xff;
    }
    return true;
}
static bool decipher_mock(uint8_t* data/* FIXME Length always 16 ? need to split chunks ?, size_t len*/) {
    for (int i=0; i<16; i++) {
        data[i] = data[i] ^ 0xff;
    }
    return true;
}


// Music playback
static void stop_music() {
	if (music.playing) {
		xm64player_stop(&music);
		xm64player_close(&music);
	}
}
static void play_menu_music() {
	stop_music();
    xm64player_open(&music, "rom:/inmemory.xm64");
    xm64player_set_loop(&music, true);
    xm64player_set_vol(&music, 0.55);
	xm64player_play(&music, MUSIC_CHANNEL);
}


// Game logic
static void init_global_state() {
    // TODO memset 0 ?
	global_state.game_state = TITLE_SCREEN;
    global_state.key_id = 0;
    global_state.player = 0;
    global_state.cursor = 0;
    memset(&global_state.players, 0, sizeof(global_state.players));
    global_state.remaining = 0;
    global_state.spawned = 0;
}

static void init_slots() {
    // Read from SRAM
    sram_read(save_slots, 0, sizeof(save_slots));

    for (int i=0; i<MAX_SLOTS; i++) {
        debugf("save_slots[%d].magic=0x%08lx\n", i, save_slots[i].magic);
        if (save_slots[i].magic == SAVE_MAGIC) {
            // Loaded successfully
            debugf("FOUND game save\n");
        } else {
            // Initialize empty slot
            debugf("Initializing empty slot\n");
            memset(&save_slots[i], 0, sizeof(save_slots[i]));
            save_slots[i].magic = SAVE_MAGIC;
            save_slots[i].key_id = 0;
        }
    }
}

static c2AABB player_bounding_box(player_t* actor) {
    c2AABB bb;
    float w = actor->w;
    float h = actor->h;
    bb.min = c2V(actor->position.v[0] - w/2.0f, actor->position.v[2] - h/2.0f);
    bb.max = c2V(actor->position.v[0] + w/2.0f, actor->position.v[2] + h/2.0f);
    return bb;
}
static c2AABB coin_bounding_box(coin_t* actor) {
    c2AABB bb;
    float w = actor->w;
    float h = actor->h;
    bb.min = c2V(actor->position.v[0] - w/2.0f, actor->position.v[2] - h/2.0f);
    bb.max = c2V(actor->position.v[0] + w/2.0f, actor->position.v[2] + h/2.0f);
    return bb;
}
static void init_player(int i) {
    players[i].w = 1.42f * PLAYER_SCALE * T3D_MODEL_SCALE;
    players[i].h = players[i].w;    // Player is expected to be a square for collisions and pathfinding
    players[i].max_y = 3.60f * PLAYER_SCALE * T3D_MODEL_SCALE;
    players[i].scale = (T3DVec3){{
        PLAYER_SCALE * global_state.players[i].slot.payload.scale,
        PLAYER_SCALE,
        PLAYER_SCALE * global_state.players[i].slot.payload.scale
    }};
    players[i].rotation = (T3DVec3){{0, ((i%2==0) ? -1 : 1) * ((i/2==0) ? 1 : 3) * M_PI/4, 0}};
    players[i].position = (T3DVec3){{
        (room.w/4) * (-1 + i*2),
        0,
        0
    }};
    players[i].direction = (T3DVec3){{0, 0, 0}};
    players[i].bbox = player_bounding_box(&players[i]);
    players[i].model = player_model;
    players[i].mat_fp = malloc_uncached(sizeof(T3DMat4FP));
    players[i].skel = t3d_skeleton_create(players[i].model);
    players[i].anim_idle = t3d_anim_create(players[i].model, "Action_Base");
    t3d_anim_attach(&players[i].anim_idle, &players[i].skel);
    players[i].anim_walk = t3d_anim_create(players[i].model, "Action_Marche");
    t3d_anim_attach(&players[i].anim_walk, &players[i].skel);
    t3d_anim_set_playing(&players[i].anim_walk, false);
    players[i].anim_win = t3d_anim_create(players[i].model, "Action_Win");
    t3d_anim_attach(&players[i].anim_win, &players[i].skel);
    players[i].anim_lose = t3d_anim_create(players[i].model, "Action_Lose");
    t3d_anim_attach(&players[i].anim_lose, &players[i].skel);
    players[i].color = global_state.players[i].slot.payload.color;
    t3d_mat4fp_from_srt_euler(players[i].mat_fp, players[i].scale.v, players[i].rotation.v, players[i].position.v);
    rspq_block_begin();
        t3d_matrix_push(players[i].mat_fp);
        t3d_model_draw_skinned(players[i].model, &players[i].skel);
        t3d_matrix_pop(1);
    players[i].dpl = rspq_block_end();
    players[i].speed = 0.0f;
}
static void init_game() {
    // Init room
    room.scale = (T3DVec3){{ROOM_SCALE, ROOM_SCALE, ROOM_SCALE}};
    room.rotation = (T3DVec3){{0, 0, 0}};
    room.position = (T3DVec3){{0, 0, 0}};
    room.w = 4.8 * ROOM_SCALE * T3D_MODEL_SCALE;
    room.h = 4.8 * ROOM_SCALE * T3D_MODEL_SCALE;
    room.max_y = 1.81f * ROOM_SCALE * T3D_MODEL_SCALE;
    room.model = room_model;
    room.mat_fp = malloc_uncached(sizeof(T3DMat4FP));
    t3d_mat4fp_from_srt_euler(room.mat_fp, room.scale.v, room.rotation.v, room.position.v);
    rspq_block_begin();
        t3d_matrix_push(room.mat_fp);
        t3d_model_draw(room.model);
        t3d_matrix_pop(1);
    room.dpl = rspq_block_end();

    // Init coins (hidden)
    for (int i=0; i<MAX_COINS; i++) {
        coins[i].w = 0.1f * COIN_SCALE * T3D_MODEL_SCALE;
        coins[i].h = coins[i].w;
        coins[i].max_y = 0.42f * COIN_SCALE * T3D_MODEL_SCALE;
        coins[i].scale = (T3DVec3){{1, 1, 1}};
        coins[i].rotation = (T3DVec3){{0, 0, 0}};
        coins[i].position = (T3DVec3){{0, 0, 0}};
        coins[i].direction = (T3DVec3){{0, 0, 0}};
        coins[i].bbox = coin_bounding_box(&coins[i]);
        coins[i].model = coin_model;
        coins[i].mat_fp = malloc_uncached(sizeof(T3DMat4FP));
        t3d_mat4fp_from_srt_euler(coins[i].mat_fp, coins[i].scale.v, coins[i].rotation.v, coins[i].position.v);
        rspq_block_begin();
            t3d_matrix_push(coins[i].mat_fp);
            t3d_model_draw(coins[i].model);
            t3d_matrix_pop(1);
        coins[i].dpl = rspq_block_end();
        coins[i].spawned = false;
    }
    
    // Init players
    for (int i=0; i<2; i++) {
        init_player(i);
    }

    // Init fonts
    for (size_t i = 0; i < 2; i++) {
        rdpq_font_style(fontbill, i, &(rdpq_fontstyle_t){ .color = global_state.players[i].slot.payload.color });
    }
}
static void free_player(int i) {
    rspq_block_free(players[i].dpl);
    t3d_skeleton_destroy(&players[i].skel);
    t3d_anim_destroy(&players[i].anim_idle);
    t3d_anim_destroy(&players[i].anim_walk);
    t3d_anim_destroy(&players[i].anim_win);
    t3d_anim_destroy(&players[i].anim_lose);
    free_uncached(players[i].mat_fp);
}
static void free_game() {
    rspq_block_free(room.dpl);
    free_uncached(room.mat_fp);
    for (int i=0; i<MAX_COINS; i++) {
        rspq_block_free(coins[i].dpl);
        free_uncached(coins[i].mat_fp);
    }
    for (int i=0; i<2; i++) {
        free_player(i);
    }
}

typedef struct {
    float h; // Angle (in degrees)
    float s; // 0 - 1
    float v; // 0 - 1
} hsv_t;

static color_t hsv2rgb(hsv_t hsv) {
    float r, g, b;
    color_t ret = {0, 0, 0, 255};
    float h = hsv.h/360;
    int i = h*6;
    float f = h * 6 - i;
    float p = hsv.v*(1 - hsv.s);
    float q = hsv.v*(1 - f*hsv.s);
    float t = hsv.v*(1 - (1 - f)*hsv.s);
    
    switch (i % 6)
    {
        case 0: r = hsv.v; g = t;     b = p;     break;
        case 1: r = q;     g = hsv.v; b = p;     break;
        case 2: r = p;     g = hsv.v; b = t;     break;
        case 3: r = p;     g = q;     b = hsv.v; break;
        case 4: r = t;     g = p;     b = hsv.v; break;
        default:r = hsv.v; g = p;     b = q;     break;
    }
    
    ret.r = r*255;
    ret.g = g*255;
    ret.b = b*255;
    return ret;
}

static void setup() {
    init_global_state();
    init_slots();
}
static void update() {
	t3d_viewport_set_projection(&viewport, T3D_DEG_TO_RAD(90.0f), 20.0f, 200.0f);
	t3d_viewport_look_at(&viewport, &camPos, &camTarget, &(T3DVec3){{0,1,0}});

    joypad_buttons_t pressed[] = {
        joypad_get_buttons_pressed(JOYPAD_PORT_1),
        joypad_get_buttons_pressed(JOYPAD_PORT_2)
    };
    joypad_buttons_t held[] = {
        joypad_get_buttons_held(JOYPAD_PORT_1),
        joypad_get_buttons_held(JOYPAD_PORT_2)
    };

	switch (global_state.game_state) {
		case TITLE_SCREEN: {
            if (pressed[JOYPAD_PORT_1].start) {
                global_state.game_state = PLAYER_1_KEYCHAIN;
                wav64_play(&sfx_blip, SFX_CHANNEL);
            }
            break;
        }
		case PLAYER_1_KEYCHAIN:
        case PLAYER_2_KEYCHAIN: {
            uint8_t tx[1] = { JOYBUS_COMMAND_ID_IDENTIFY };
            uint8_t rx[3];
            bool ok = send_joybus_command(1, 3, tx, rx);
            if (ok) {
                // Keychain ID is 0xdaba00 (third byte contains key id)
                if (rx[0] == 0xda && rx[1] == 0xba) {
                    global_state.key_id = rx[2];
                    // If key is empty, need to initialize it
                    if (global_state.key_id == 0) {
                        global_state.game_state++;  // PLAYER_n_INIT_KEY
                        wav64_play(&sfx_blip, SFX_CHANNEL);
                    } else {
                        if (global_state.player > 0 && global_state.key_id == global_state.players[0].slot.key_id) {
                            // TODO FAIL / ERROR MESSAGE
                            wav64_play(&sfx_denied, SFX_CHANNEL);
                        } else {
                            // Try do decipher all slots with a corresponding key id
                            for (int i=0; i<MAX_SLOTS; i++) {
                                // Ignore empty slots
                                if (!slotIsEmpty(&save_slots[i]) && !payloadIsValid(&save_slots[i]) && save_slots[i].key_id == global_state.key_id) {
                                    // TODO Should make a copy of payload
                                    bool ok = decipher(save_slots[i].raw);
                                    // TODO Should handle payload magic comparison here instead of within decipher()
                                    // TODO Retry mechanism ?
                                }
                            }
                            global_state.game_state += 2;   // PLAYER_n_SELECT
                            wav64_play(&sfx_blip, SFX_CHANNEL);
                        }
                    }
                }
            }
#if DEBUG_SHORTCUTS
            // Add a way to decipher slots in ares
            if (pressed[global_state.player].start) {
                if (held[global_state.player].b) {
                    global_state.key_id = 0;
                    global_state.game_state++;  // PLAYER_n_INIT_KEY
                } else {
                    global_state.key_id = 1;
                    for (int i=0; i<MAX_SLOTS; i++) {
                        // Ignore empty slots
                        if (!slotIsEmpty(&save_slots[i]) && !payloadIsValid(&save_slots[i]) && save_slots[i].key_id == global_state.key_id) {
                            decipher_mock(save_slots[i].raw);
                        }
                    }
                    global_state.game_state += 2;   // PLAYER_n_SELECT
                }
                wav64_play(&sfx_blip, SFX_CHANNEL);
            }
#endif
            break;
        }
        case PLAYER_1_INIT_KEY:
        case PLAYER_2_INIT_KEY: {
            if (pressed[global_state.player].start) {
                // Generate a random unique key id
                do {
                    global_state.key_id = 1 + rand() % 0xff;
                } while (!keyIsUnique(global_state.key_id));
                // Init new key
                debugf("Generate new key\n");
                uint8_t tx[2] = { 0xda, global_state.key_id };
                uint8_t rx[1];
                bool ok = send_joybus_command(2, 1, tx, rx);
                bool done;
                if (ok) {
                    // Poll until info command returns the expected key id
                    uint8_t txid[1] = { JOYBUS_COMMAND_ID_IDENTIFY };
                    uint8_t rxid[3];
                    for (int i=5; i>0; i++) {
                        bool okid = send_joybus_command(1, 3, txid, rxid);
                        if (okid && rxid[0] == 0xda && rxid[1] == 0xba && rxid[2] == global_state.key_id) {
                            global_state.game_state++;  // PLAYER_n_SELECT;
                            wav64_play(&sfx_blip, SFX_CHANNEL);
                            done = true;
                            break;
                        }
                    }
                }
                // Failed to init key
                if (!done) {
                    wav64_play(&sfx_denied, SFX_CHANNEL);
                }
            }
            break;
        }
		case PLAYER_1_SELECT:
        case PLAYER_2_SELECT: {
            // Move selection cursor
            if (pressed[global_state.player].d_right) {
                global_state.cursor++;
                if (global_state.cursor > MAX_SLOTS - 1) {
                    global_state.cursor = 0;
                }
            }
            if (pressed[global_state.player].d_left) {
                global_state.cursor--;
                if (global_state.cursor < 0) {
                    global_state.cursor = MAX_SLOTS - 1;
                }
            }
            // Erase slot
            if (pressed[global_state.player].a && held[global_state.player].z) {
                int i = global_state.cursor;
                if (!slotIsEmpty(&save_slots[i]) && payloadIsValid(&save_slots[i]) && save_slots[i].key_id == global_state.key_id) {
                    save_slots[i].key_id = 0;
                    save_slots[i].payload.magic = PAYLOAD_MAGIC;
                }
                // Write to SRAM
                sram_write(&save_slots, 0, sizeof(save_slots));
            }
            // Erase key and all related slots
            if (pressed[global_state.player].b && held[global_state.player].z) {
                for (int i=0; i<MAX_SLOTS; i++) {
                    // Ignore empty/ciphered slots
                    if (!slotIsEmpty(&save_slots[i]) && payloadIsValid(&save_slots[i]) && save_slots[i].key_id == global_state.key_id) {
                        save_slots[i].key_id = 0;
                        save_slots[i].payload.magic = PAYLOAD_MAGIC;
                    }
                }
                // Write to SRAM
                sram_write(&save_slots, 0, sizeof(save_slots));
                // Erase key
                debugf("Erase key\n");
                global_state.key_id = 0;
                uint8_t tx[1] = { 0xad };
                uint8_t rx[1];
                bool ok = send_joybus_command(1, 1, tx, rx);
                bool done;
                if (ok) {
                    // Poll until info command returns the expected key id
                    uint8_t txid[1] = { JOYBUS_COMMAND_ID_IDENTIFY };
                    uint8_t rxid[3];
                    for (int i=5; i>0; i++) {
                        bool okid = send_joybus_command(1, 3, txid, rxid);
                        if (okid && rxid[0] == 0xda && rxid[1] == 0xba && rxid[2] == 0x00) {
                            global_state.game_state--;  // PLAYER_n_INIT_KEY
                            wav64_play(&sfx_blip, SFX_CHANNEL);
                            done = true;
                            break;
                        }
                    }
                }
                // Failed to erase key
                if (!done) {
                    wav64_play(&sfx_denied, SFX_CHANNEL);
                }
            }
            // On selection, copy existing slot into p1_active_slot (or initialize it empty)
            if (pressed[global_state.player].start) {
                int i = global_state.cursor;
                // Initialize an empty slot ?
                if (slotIsEmpty(&save_slots[i])) {
                    save_slots[i].key_id = global_state.key_id;
                    save_slots[i].payload.magic = PAYLOAD_MAGIC;
                    // TODO memset? TODO Function to initialize empty slot ?
                    hsv_t hsv = {rand() % 360, 1.0f, 1.0f};
                    save_slots[i].payload.color = hsv2rgb(hsv);
                    save_slots[i].payload.scale = 1.0f;
                    save_slots[i].payload.coins = 10;   // 10 free coins when creating a slot --> need to forbid playing against a slot using the same key !!!
                }
                // Reject locked slots
                if (!payloadIsValid(&save_slots[i])) {
                    wav64_play(&sfx_denied, SFX_CHANNEL);
                } else {
                    // Copy to active player slot
                    global_state.players[global_state.player].idx = global_state.cursor;
                    memcpy(&global_state.players[global_state.player].slot, &save_slots[i], sizeof(save_slots[i]));
                    global_state.cursor = 0;
                    global_state.game_state++;  // PLAYER_n_EDIT;
                    wav64_play(&sfx_blip, SFX_CHANNEL);
                    init_player(global_state.player);
                    // Player position
                    players[global_state.player].rotation = (T3DVec3){{0, global_state.player == 0 ? (M_PI/8) : -(M_PI/8), 0}};
                    players[global_state.player].position = (T3DVec3){{global_state.player == 0 ? 20 : -20, 120, 150}};
                }
            }
            break;
        }
		case PLAYER_1_EDIT:
        case PLAYER_2_EDIT: {
	        t3d_viewport_look_at(&viewport, &camPos, &(T3DVec3){{0,160,0}}, &(T3DVec3){{0,1,0}});

            // Edit player color with Z + joystick (HSV to RGB)
            if (held[global_state.player].z) {
                joypad_inputs_t joypad = joypad_get_inputs(global_state.player);
                if (joypad.stick_x != 0.0f || joypad.stick_y != 0.0f) {
                    float angle = fm_atan2f((float)joypad.stick_y, (float)joypad.stick_x);
                    angle *= 180.0f/M_PI;
                    if (angle < 0.0f) {
                        angle += 360;
                    }
                    T3DVec3 newDir = {0};
                    newDir.v[0] = (float)joypad.stick_x * 0.01f;
                    newDir.v[2] = (float)joypad.stick_y * 0.01f;
                    float length = sqrtf(t3d_vec3_len2(&newDir));
                    hsv_t hsv = {angle, length, length};
                    color_t rgb = hsv2rgb(hsv);
                    global_state.players[global_state.player].slot.payload.color = rgb;
                    players[global_state.player].color = rgb;
                }
            }

            // Edit player scale with D-Pad Left / Right
            if (pressed[global_state.player].d_right && global_state.players[global_state.player].slot.payload.scale < 1.5f) {
                global_state.players[global_state.player].slot.payload.scale += 0.1f;
                players[global_state.player].scale.v[0] = PLAYER_SCALE * global_state.players[global_state.player].slot.payload.scale;
                players[global_state.player].scale.v[2] = PLAYER_SCALE * global_state.players[global_state.player].slot.payload.scale;
            }
            if (pressed[global_state.player].d_left && global_state.players[global_state.player].slot.payload.scale > 0.5f) {
                global_state.players[global_state.player].slot.payload.scale -= 0.1f;
                players[global_state.player].scale.v[0] = PLAYER_SCALE * global_state.players[global_state.player].slot.payload.scale;
                players[global_state.player].scale.v[2] = PLAYER_SCALE * global_state.players[global_state.player].slot.payload.scale;
            }

            // Chose to withdraw coins TO BE SUBTRACTED IMMEDIATELY AND STORED IN SRAM
            if (pressed[global_state.player].d_up && global_state.players[global_state.player].withdrawn < global_state.players[global_state.player].slot.payload.coins) {
                global_state.players[global_state.player].withdrawn++;
            }
            if (pressed[global_state.player].d_down && global_state.players[global_state.player].withdrawn > 0) {
                global_state.players[global_state.player].withdrawn--;
            }

            if (pressed[global_state.player].start && global_state.players[global_state.player].withdrawn > 0) {
                global_state.players[global_state.player].slot.payload.coins -= global_state.players[global_state.player].withdrawn;
                memcpy(&save_slots[global_state.players[global_state.player].idx], &global_state.players[global_state.player].slot, sizeof(global_state.players[global_state.player].slot));

                uint8_t tx[1] = { JOYBUS_COMMAND_ID_IDENTIFY };
                uint8_t rx[3];
                bool ok = send_joybus_command(1, 3, tx, rx);
                if (ok) {
                    // Keychain ID is 0xdaba00 (third byte contains key id)
                    if (rx[0] == 0xda && rx[1] == 0xba) {
                        uint8_t key_id = rx[2]; // FIXME should match global_state.key_id
                        // Cipher all slots matching the key id
                        for (int i=0; i<MAX_SLOTS; i++) {
                            // Ignore empty/ciphered slots
                            if (!slotIsEmpty(&save_slots[i]) && payloadIsValid(&save_slots[i]) && save_slots[i].key_id == global_state.key_id) {
                                bool ok = cipher(save_slots[i].raw);
                            }
                        }
                    }
#if DEBUG_SHORTCUTS
                    else {
                        // Add a way to cipher slots in ares
                        for (int i=0; i<MAX_SLOTS; i++) {
                            // Ignore empty/ciphered slots
                            if (!slotIsEmpty(&save_slots[i]) && payloadIsValid(&save_slots[i]) && save_slots[i].key_id == global_state.key_id) {
                                cipher_mock(save_slots[i].raw);
                            }
                        }
                    }
#endif
                }
                // Write to SRAM
                sram_write(&save_slots, 0, sizeof(save_slots));
                global_state.game_state++;  // PLAYER_n_DONE;
                wav64_play(&sfx_blip, SFX_CHANNEL);
                // Player position
                players[global_state.player].rotation = (T3DVec3){{0, 0, 0}};
                players[global_state.player].position = (T3DVec3){{0, 130, 165}};
            }
            break;
        }
        case PLAYER_1_DONE:
        case PLAYER_2_DONE: {
	        t3d_viewport_look_at(&viewport, &camPos, &(T3DVec3){{0,160,0}}, &(T3DVec3){{0,1,0}});

            uint8_t tx[1] = { JOYBUS_COMMAND_ID_IDENTIFY };
            uint8_t rx[3];
            bool ok = send_joybus_command(1, 3, tx, rx);
            if (!ok) {
                global_state.game_state++;  // PLAYER_2_KEYCHAIN or SETUP_SCREEN
                global_state.player++;
                wav64_play(&sfx_blip, SFX_CHANNEL);
            }
#if DEBUG_SHORTCUTS
            // Add a way to go on in ares
            if (pressed[global_state.player].start) {
                free_player(global_state.player);
                global_state.game_state++;  // PLAYER_2_KEYCHAIN or SETUP_SCREEN
                global_state.player++;
                wav64_play(&sfx_blip, SFX_CHANNEL);
            }
#endif
            break;
        }
		case SETUP_SCREEN: {
            for (int i=0; i<2; i++) {
                if (pressed[i].d_up && !global_state.players[i].ready && global_state.players[i].bet < global_state.players[i].withdrawn) {
                    global_state.players[i].bet++;
                }
                if (pressed[i].d_down && !global_state.players[i].ready && global_state.players[i].bet > 0) {
                    global_state.players[i].bet--;
                }
                if (pressed[i].start && global_state.players[i].bet > 0) {
                    global_state.players[i].ready = true;
                }
            }
            // Add bonus coins depending on bet
            global_state.remaining = (global_state.players[0].bet + global_state.players[1].bet) / 5;
            if (global_state.players[0].ready && global_state.players[1].ready) {
                global_state.game_state = IN_GAME;
                global_state.remaining += global_state.players[0].bet + global_state.players[1].bet;
                global_state.players[0].ready = false;
                global_state.players[1].ready = false;
                init_game();
            }
            break;
        }
		case IN_GAME: {
            for (int i=0; i<2; i++) {
                joypad_inputs_t joypad = joypad_get_inputs(i);
                T3DVec3 newDir = {0};
                newDir.v[0] = (float)joypad.stick_x * 0.10f;
                newDir.v[2] = -(float)joypad.stick_y * 0.10f;
                float speed = sqrtf(t3d_vec3_len2(&newDir));
                // Smooth movements and stop
                if(speed > 0.15f) {
                    newDir.v[0] /= speed;
                    newDir.v[2] /= speed;
                    players[i].direction = newDir;
                    float newAngle = -atan2f(players[i].direction.v[0], players[i].direction.v[2]);
                    players[i].rotation.v[1] = t3d_lerp_angle(players[i].rotation.v[1], newAngle, 0.5f);
                    players[i].speed = t3d_lerp(players[i].speed, speed * 0.3f, 0.15f);
                } else {
                    players[i].speed = 0.0f;
                }
                // Move player
                players[i].position.v[0] += players[i].direction.v[0] * players[i].speed;
                players[i].position.v[2] += players[i].direction.v[2] * players[i].speed;
            }

            // Collision handling
            for (size_t i = 0; i < 2; i++) {
                // Players cannot move outside the room
                if(players[i].position.v[0] < -(room.w/2.0f - players[i].w/2.0f))   players[i].position.v[0] = -(room.w/2.0f - players[i].w/2.0f);
                if(players[i].position.v[0] >  (room.w/2.0f - players[i].w/2.0f))   players[i].position.v[0] =  (room.w/2.0f - players[i].w/2.0f);
                if(players[i].position.v[2] < -(room.h/2.0f - players[i].h/2.0f))   players[i].position.v[2] = -(room.h/2.0f - players[i].h/2.0f);
                if(players[i].position.v[2] >  (room.h/2.0f - players[i].h/2.0f))   players[i].position.v[2] =  (room.h/2.0f - players[i].h/2.0f);
                // Coins
                for (int j=0; j<MAX_COINS; j++) {
                    if (coins[j].spawned) {
                        c2Manifold m;
                        c2AABBtoAABBManifold(players[i].bbox, coins[j].bbox, &m);
                        if (m.count && m.depths[0] > 0) {
                            // Collect coin
                            coins[j].spawned = false;
                            global_state.players[i].collected++;
                            global_state.spawned--;
                            wav64_play(&sfx_blip, SFX_CHANNEL);
                        }
                    }
                }
                // Other players
                for (int j=0; j<2; j++) {
                    if (i != j) {
                        c2Manifold m;
                        c2AABBtoAABBManifold(players[i].bbox, players[j].bbox, &m);
                        if (m.count && m.depths[0] > 0) {
                            players[i].position.v[0] -= m.n.x * m.depths[0]/2.0f;
                            players[i].position.v[2] -= m.n.y * m.depths[0]/2.0f;
                            players[j].position.v[0] += m.n.x * m.depths[0]/2.0f;
                            players[j].position.v[2] += m.n.y * m.depths[0]/2.0f;
                            players[i].bbox = player_bounding_box(&players[i]);
                            players[j].bbox = player_bounding_box(&players[j]);
                        }
                    }
                }
            }

            // Update bounding boxes
            for (size_t i = 0; i < 2; i++) {
                players[i].bbox = player_bounding_box(&players[i]);
            }

            // Rotate coins
            for (int i=0; i<MAX_COINS; i++) {
                coins[i].rotation.v[1] += frametime * 4.0f;
            }

            // Random coin spawn
            if (global_state.remaining > 0 && global_state.spawned < MAX_COINS && (rand() % 100) > 96) {
                for (int j=0; j<MAX_COINS; j++) {
                    if (!coins[j].spawned) {
                        global_state.spawned++;
                        global_state.remaining--;
                        coins[j].rotation = (T3DVec3){{0, rand() % 4, 0}};
                        coins[j].position = (T3DVec3){{
                            (room.w * ((float)rand()/(float)RAND_MAX)) - room.w/2,
                            0,
                            (room.h * ((float)rand()/(float)RAND_MAX)) - room.h/2
                        }};
                        coins[j].bbox = coin_bounding_box(&coins[j]);
                        coins[j].spawned = true;
                        break;
                    }
                }
            }
            if (global_state.remaining == 0 && global_state.spawned == 0) {
                global_state.game_state = RESULT_SCREEN;
                global_state.players[0].withdrawn += global_state.players[0].collected - global_state.players[0].bet;
                global_state.players[1].withdrawn += global_state.players[1].collected - global_state.players[1].bet;
                free_game();
            }
            break;
        }
		case RESULT_SCREEN: {
            uint8_t tx[1] = { JOYBUS_COMMAND_ID_IDENTIFY };
            uint8_t rx[3];
            bool ok = send_joybus_command(1, 3, tx, rx);
            if (ok) {
                // Keychain ID is 0xdaba00 (third byte contains key id)
                if (rx[0] == 0xda && rx[1] == 0xba) {
                    uint8_t key_id = rx[2];
                    
                    // Identify player by key id
                    for (int i=0; i<2; i++) {
                        if (key_id == global_state.players[i].slot.key_id && !global_state.players[i].saved) {
                            // Recover withdrawn coins
                            global_state.players[i].slot.payload.coins += global_state.players[i].withdrawn;
                            memcpy(&save_slots[global_state.players[i].idx], &global_state.players[i].slot, sizeof(global_state.players[i].slot));
                            bool ok = cipher(save_slots[global_state.players[i].idx].raw);
                            // Write to SRAM
                            sram_write(&save_slots, 0, sizeof(save_slots));
                            wav64_play(&sfx_blip, SFX_CHANNEL);
                            global_state.players[i].saved = true;
                        }
                    }
                }
            }
            // Both players press A to play another round
            for (int i=0; i<2; i++) {
                if (pressed[i].a && !global_state.players[0].saved && !global_state.players[1].saved && global_state.players[0].withdrawn > 0 && global_state.players[1].withdrawn > 0) {
                    global_state.players[i].ready = true;
                }
#if DEBUG_SHORTCUTS
                // Add a way to go on in ares
                if (pressed[i].start && !global_state.players[i].saved) {
                    // Recover withdrawn coins
                    global_state.players[i].slot.payload.coins += global_state.players[i].withdrawn;
                    memcpy(&save_slots[global_state.players[i].idx], &global_state.players[i].slot, sizeof(global_state.players[i].slot));
                    bool ok = cipher_mock(save_slots[global_state.players[i].idx].raw);
                    // Write to SRAM
                    sram_write(&save_slots, 0, sizeof(save_slots));
                    wav64_play(&sfx_blip, SFX_CHANNEL);
                    global_state.players[i].saved = true;
                }
#endif
            }
            if (global_state.players[0].ready && global_state.players[1].ready) {
                global_state.game_state = SETUP_SCREEN;
                for (int i=0; i<2; i++) {
                    global_state.players[i].ready = false;
                    global_state.players[i].bet = 0;
                    global_state.players[i].collected = 0;
                }
            }
            // Then back to title screen
            if (pressed[0].start && global_state.players[0].saved && global_state.players[1].saved) {
                init_global_state();
            }
            break;
        }
    }
}


// Checkered background
static void draw_bg(sprite_t* pattern, sprite_t* gradient, float offset, color_t base_color) {
  rdpq_mode_push();
  
  rdpq_set_mode_standard();
  rdpq_mode_begin();
    rdpq_mode_blender(0);
    rdpq_mode_alphacompare(0);
    rdpq_mode_combiner(RDPQ_COMBINER2(
      (TEX0,0,TEX1,0), (0,0,0,1),
      (COMBINED,0,PRIM,0), (0,0,0,1)
    ));
    rdpq_mode_dithering(DITHER_BAYER_BAYER);
    rdpq_mode_filter(FILTER_BILINEAR);
  rdpq_mode_end();

  rdpq_set_prim_color(base_color);

  offset = fmodf(offset, 64.0f);
  rdpq_texparms_t param_pattern = {
    .s = {.repeats = REPEAT_INFINITE, .mirror = true, .translate = offset, .scale_log = -1},
    .t = {.repeats = REPEAT_INFINITE, .mirror = true, .translate = offset, .scale_log = -1},
  };
  rdpq_texparms_t param_grad = {
    .s = {.repeats = REPEAT_INFINITE},
    .t = {.repeats = 1, .scale_log = 2},
  };
  rdpq_tex_multi_begin();
    rdpq_sprite_upload(TILE0, pattern, &param_pattern);
    rdpq_sprite_upload(TILE1, gradient, &param_grad);
  rdpq_tex_multi_end();

  rdpq_texture_rectangle(TILE0, 0,0, display_get_width(), display_get_height(), 0, 0);

  rdpq_mode_pop();
}

static void drawbox(BoxDef* bd, color_t col) {
    int w = bd->w;
    int h = bd->h;
    int w2, h2;
    if (w < bd->spr.cornersize*2)
        w = bd->spr.cornersize*2;
    if (h < bd->spr.cornersize*2)
        h = bd->spr.cornersize*2;
    w2 = w/2;
    h2 = h/2;

    // Initialize the drawing mode
    rdpq_set_mode_standard();
    rdpq_set_prim_color(col);
    rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);

    // Background
    if (bd->spr.boxback != NULL)
    {
        int cornersizepad = bd->spr.cornersize - 6;
        rdpq_mode_combiner(RDPQ_COMBINER1((TEX0,0,PRIM,0), (TEX0,0,PRIM,0)));
        rdpq_tex_upload(TILE0, &bd->spr.boxbacksurface, &((rdpq_texparms_t){.s={.repeats=REPEAT_INFINITE},.t={.repeats=REPEAT_INFINITE}}));
        rdpq_texture_rectangle(TILE0, bd->x-w2+cornersizepad, bd->y-h2+cornersizepad, bd->x+w2-cornersizepad, bd->y+h2-cornersizepad, 0, 0);
    }

    // Corners
    rdpq_mode_combiner(RDPQ_COMBINER1((TEX0,0,PRIM,0), (TEX0,0,PRIM,0)));
    rdpq_sprite_blit(bd->spr.boxcorner, bd->x-w2, bd->y-h2, NULL);
    rdpq_sprite_blit(bd->spr.boxcorner, bd->x+w2-bd->spr.cornersize, bd->y-h2, &((rdpq_blitparms_t){.flip_x=true}));
    rdpq_sprite_blit(bd->spr.boxcorner, bd->x-w2, bd->y+h2-bd->spr.cornersize, &((rdpq_blitparms_t){.flip_y=true}));
    rdpq_sprite_blit(bd->spr.boxcorner, bd->x+w2-bd->spr.cornersize, bd->y+h2-bd->spr.cornersize, &((rdpq_blitparms_t){.flip_x=true, .flip_y=true}));

    // Edges
    if (w > bd->spr.cornersize*2)
    {
        rdpq_tex_upload_sub(TILE0, &bd->spr.boxedgesurface, NULL, bd->spr.cornersize, 0, bd->spr.cornersize*2, bd->spr.cornersize);
        rdpq_texture_rectangle(TILE0, bd->x-w2+bd->spr.cornersize, bd->y-h2, bd->x+w2-bd->spr.cornersize, bd->y-h2+bd->spr.cornersize, 0, 0);
        rdpq_tex_upload_sub(TILE0, &bd->spr.boxedgesurface, NULL, 0, bd->spr.cornersize, bd->spr.cornersize, bd->spr.cornersize*2);
        rdpq_set_tile_size(TILE0, 0, 0, bd->spr.cornersize, bd->spr.cornersize);
        rdpq_texture_rectangle(TILE0, bd->x-w2+bd->spr.cornersize, bd->y+h2-bd->spr.cornersize, bd->x+w2-bd->spr.cornersize, bd->y+h2, 0, 0);
    }
    if (h > bd->spr.cornersize*2)
    {
        rdpq_tex_upload_sub(TILE0, &bd->spr.boxedgesurface, NULL, 0, 0, bd->spr.cornersize, bd->spr.cornersize);
        rdpq_texture_rectangle(TILE0, bd->x-w2, bd->y-h2+bd->spr.cornersize, bd->x-w2+bd->spr.cornersize, bd->y+h2-bd->spr.cornersize, 0, 0);
        rdpq_tex_upload_sub(TILE0, &bd->spr.boxedgesurface, NULL, bd->spr.cornersize, bd->spr.cornersize, bd->spr.cornersize*2, bd->spr.cornersize*2);
        rdpq_set_tile_size(TILE0, 0, 0, bd->spr.cornersize, bd->spr.cornersize);
        rdpq_texture_rectangle(TILE0, bd->x+w2-bd->spr.cornersize, bd->y-h2+bd->spr.cornersize, bd->x+w2, bd->y+h2-bd->spr.cornersize, 0, 0);
    }
}

static void draw_slot(int i, slot_t* slot, bool highlighted) {
    int y = 140;

    bdef_slot.x = 55 + i*70;
    bdef_slot.y = y + 30;
    bdef_slot.w = 65;
    bdef_slot.h = 100;
    color_t c = slotIsEmpty(slot)
        ? RGBA32(200, 255, 200, 255)
        : (payloadIsValid(slot)
            ? slot->payload.color
            : RGBA32(200, 200, 200, 255));
    drawbox(&bdef_slot, c);
    if (highlighted) {
        bdef_selected.x = bdef_slot.x;
        bdef_selected.y = bdef_slot.y;
        bdef_selected.w = bdef_slot.w;
        bdef_selected.h = bdef_slot.h;
        drawbox(&bdef_selected, (color_t){128, 255, 128, 255});
    }
    rdpq_set_prim_color((color_t){255, 255, 255, 255});

    static rdpq_textparms_t slotparms = { .align = ALIGN_LEFT, .width = 70, };
    if (slotIsEmpty(slot)) {
        rdpq_text_printf(&slotparms, FONT_BUILTIN_DEBUG_MONO, 39 + i*70, y+40, "EMPTY");
    } else {
        if (payloadIsValid(slot)) {
            rdpq_text_printf(&slotparms, FONT_BUILTIN_DEBUG_MONO, 60 + i*70, y+35, "%ld", slot->payload.coins);
            rdpq_set_mode_standard();
            rdpq_mode_filter(FILTER_BILINEAR);
            rdpq_mode_alphacompare(1);
            rdpq_sprite_blit(coin_spr, 30 + i*70, y + 20, &(rdpq_blitparms_t){
                .scale_x = .5f, .scale_y = .5f,
            });
            rdpq_sprite_blit(arrows_spr, 30 + i*70, y + 50, &(rdpq_blitparms_t){
                .scale_x = slot->payload.scale * .55f, .scale_y = .55f,
            });
        } else {
            rdpq_set_mode_standard();
            rdpq_mode_filter(FILTER_BILINEAR);
            rdpq_mode_alphacompare(1);
            rdpq_sprite_blit(lock_spr, 32 + i*70, y, &(rdpq_blitparms_t){
                .scale_x = .9f, .scale_y = .9f,
            });
        }
    }
}


// 3D scene render
static void render_3d() {
	t3d_frame_start();
	t3d_viewport_attach(&viewport);

	t3d_screen_clear_color(RGBA32(80, 80, 80, 255));
	t3d_screen_clear_depth();
	
	t3d_light_set_ambient(colorAmbient);
	t3d_light_set_directional(0, colorDir, &lightDirVec);
	t3d_light_set_count(1);

    if (global_state.game_state != IN_GAME) {
	    draw_bg(bg_pattern, bg_gradient, gtime * 4.0f, RGBA32(0xbb, 0xff, 0xbb, 0xff));
    }
    
	switch (global_state.game_state) {
		case PLAYER_1_EDIT:
        case PLAYER_2_EDIT:
		case PLAYER_1_DONE:
        case PLAYER_2_DONE: {
            t3d_anim_set_playing(&players[global_state.player].anim_idle, true);
            t3d_anim_set_playing(&players[global_state.player].anim_walk, false);
            t3d_anim_update(&players[global_state.player].anim_idle, frametime);
            t3d_skeleton_update(&players[global_state.player].skel);
            t3d_mat4fp_from_srt_euler(players[global_state.player].mat_fp, players[global_state.player].scale.v, players[global_state.player].rotation.v, players[global_state.player].position.v);
            rdpq_set_prim_color(players[global_state.player].color);
            rspq_block_run(players[global_state.player].dpl);
            break;
        }
		case IN_GAME: {
            // Room
            rspq_block_run(room.dpl);

            // Coins
            for (int i=0; i<MAX_COINS; i++) {
                if (coins[i].spawned) {
                    t3d_mat4fp_from_srt_euler(coins[i].mat_fp, coins[i].scale.v, coins[i].rotation.v, coins[i].position.v);
                    rspq_block_run(coins[i].dpl);
                }
            }

            // Players
            for (int i=0; i<2; i++) {
                if (players[i].speed > 0.0f) {
                    // TODO only set anim when switching state ?
                    t3d_anim_set_playing(&players[i].anim_walk, true);
                    t3d_anim_set_playing(&players[i].anim_idle, false);
                    t3d_anim_set_speed(&players[i].anim_walk, players[i].speed/3.0f + 0.15f);
                    t3d_anim_update(&players[i].anim_walk, frametime);
                } else {
                    // TODO only set anim when switching state ?
                    t3d_anim_set_playing(&players[i].anim_idle, true);
                    t3d_anim_set_playing(&players[i].anim_walk, false);
                    t3d_anim_update(&players[i].anim_idle, frametime);
                }
                t3d_skeleton_update(&players[i].skel);
                t3d_mat4fp_from_srt_euler(players[i].mat_fp, players[i].scale.v, players[i].rotation.v, players[i].position.v);
                rdpq_set_prim_color(players[i].color);
                rspq_block_run(players[i].dpl);
            }

            // Billboards
            for (int i=0; i<2; i++) {
                // Display billboard
                T3DVec3 billboardPos = (T3DVec3){{
                    players[i].position.v[0],
                    players[i].position.v[1] + BILLBOARD_YOFFSET,
                    players[i].position.v[2]
                }};
                T3DVec3 billboardScreenPos;
                t3d_viewport_calc_viewspace_pos(&viewport, &billboardScreenPos, &billboardPos);
                int x = floorf(billboardScreenPos.v[0]);
                int y = floorf(billboardScreenPos.v[1]);
                rdpq_sync_pipe(); // Hardware crashes otherwise
                rdpq_sync_tile(); // Hardware crashes otherwise
                rdpq_text_printf(&(rdpq_textparms_t){ .style_id = i }, FONT_BILLBOARD, x-5, y-16, "P%d", i+1);
            }
            break;
        }
        default:
            break;
    }
}


// 2D overlay render
static void render_2d() {
	rdpq_sync_pipe();

	switch (global_state.game_state) {
		case TITLE_SCREEN: {
            rdpq_text_printf(&textparms, FONT_HALODEK, 0, 60, "KEYCHAIN");
            rdpq_text_printf(&textparms, FONT_HALODEK, 0, 100, "DEMO");
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 140, "Press START");
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 210, "Powered by            !");
            rdpq_set_mode_standard();
            rdpq_mode_filter(FILTER_BILINEAR);
            rdpq_mode_alphacompare(1);
            rdpq_sprite_blit(baochip, 170, 185, &(rdpq_blitparms_t){
                .scale_x = 1, .scale_y = 1,
            });
            break;
        }
		case PLAYER_1_KEYCHAIN:
        case PLAYER_2_KEYCHAIN: {
            rdpq_text_printf(&textparms, FONT_HALODEK_24, 0, 40, "PLAYER %d", global_state.player + 1);
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 70, "Plug your keychain in port 4");
            for (int i=0; i<MAX_SLOTS; i++) {
                draw_slot(i, &save_slots[i], false);
            }
            break;
        }
		case PLAYER_1_INIT_KEY:
        case PLAYER_2_INIT_KEY: {
            rdpq_text_printf(&textparms, FONT_HALODEK_24, 0, 40, "PLAYER %d", global_state.player + 1);
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 70, "Press START to initialize the keychain");
            break;
        }
		case PLAYER_1_SELECT:
        case PLAYER_2_SELECT: {
            rdpq_text_printf(&textparms, FONT_HALODEK_24, 0, 40, "PLAYER %d", global_state.player + 1);
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 70, "Select your character");
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 225, "Key ID: %d", global_state.key_id);
            for (int i=0; i<MAX_SLOTS; i++) {
                draw_slot(i, &save_slots[i], i == global_state.cursor);
            }
            break;
        }
		case PLAYER_1_EDIT:
        case PLAYER_2_EDIT: {
            rdpq_text_printf(&textparms, FONT_HALODEK_24, 0, 40, "PLAYER %d", global_state.player + 1);
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 70, "Customize your character and withdraw coins");
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 80, "Withdraw: %ld/%ld", global_state.players[global_state.player].withdrawn, global_state.players[global_state.player].slot.payload.coins);
            draw_slot(global_state.player * 3, &global_state.players[global_state.player].slot, false);
            break;
        }
		case PLAYER_1_DONE:
        case PLAYER_2_DONE: {
            rdpq_text_printf(&textparms, FONT_HALODEK_24, 0, 40, "PLAYER %d", global_state.player + 1);
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 70, "Unplug your keychain from port 4");
            break;
        }
		case SETUP_SCREEN: {
            rdpq_text_printf(&textparms, FONT_HALODEK_24, 0, 40, "GAME SETTINGS");
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 70, "Place your bets");
            rdpq_text_printf(&(rdpq_textparms_t){ .align = ALIGN_LEFT, .width = 40 }, FONT_BUILTIN_DEBUG_MONO, 90, 140, "Bet P1");
            rdpq_text_printf(&(rdpq_textparms_t){ .align = ALIGN_CENTER, .width = 40 }, FONT_BUILTIN_DEBUG_MONO, 140, 140, "Bonus");
            rdpq_text_printf(&(rdpq_textparms_t){ .align = ALIGN_RIGHT, .width = 40 }, FONT_BUILTIN_DEBUG_MONO, 190, 140, "Bet P2");
            rdpq_text_printf(&(rdpq_textparms_t){ .align = ALIGN_LEFT, .width = 40 }, FONT_BUILTIN_DEBUG_MONO, 90, 150, "%ld/%ld", global_state.players[0].bet, global_state.players[0].withdrawn);
            rdpq_text_printf(&(rdpq_textparms_t){ .align = ALIGN_CENTER, .width = 40 }, FONT_BUILTIN_DEBUG_MONO, 140, 150, "%ld", global_state.remaining);
            rdpq_text_printf(&(rdpq_textparms_t){ .align = ALIGN_RIGHT, .width = 40 }, FONT_BUILTIN_DEBUG_MONO, 190, 150, "%ld/%ld", global_state.players[1].bet, global_state.players[1].withdrawn);
            rdpq_text_printf(&(rdpq_textparms_t){ .align = ALIGN_CENTER, .width = 40 }, FONT_BUILTIN_DEBUG_MONO, 140, 180, "Total");
            rdpq_text_printf(&(rdpq_textparms_t){ .align = ALIGN_CENTER, .width = 40 }, FONT_BUILTIN_DEBUG_MONO, 140, 190, "%ld", global_state.remaining + global_state.players[0].bet + global_state.players[1].bet);
            draw_slot(0, &global_state.players[0].slot, global_state.players[0].ready);
            draw_slot(3, &global_state.players[1].slot, global_state.players[1].ready);
            break;
        }
		case IN_GAME: {
            rdpq_text_printf(&(rdpq_textparms_t){ .align = ALIGN_LEFT, .width = 40 }, FONT_BUILTIN_DEBUG_MONO, 10, 10, "P1: %ld", global_state.players[0].collected);
            rdpq_text_printf(&(rdpq_textparms_t){ .align = ALIGN_RIGHT, .width = 40 }, FONT_BUILTIN_DEBUG_MONO, 270, 10, "P2: %ld", global_state.players[1].collected);
            break;
        }
		case RESULT_SCREEN: {
            rdpq_text_printf(&textparms, FONT_HALODEK_24, 0, 40, "RESULTS");
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 70, (global_state.players[0].saved && global_state.players[1].saved) ? "Press START to go back to main menu" : "Plug your keychains in port 4");
            if (!global_state.players[0].saved && !global_state.players[1].saved && global_state.players[0].withdrawn > 0 && global_state.players[1].withdrawn > 0) {
                rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 80, "Or both players press A to bet again");
            }
            int32_t gain[] = {
                global_state.players[0].collected - global_state.players[0].bet,
                global_state.players[1].collected - global_state.players[1].bet
            };
            rdpq_text_printf(&(rdpq_textparms_t){ .align = ALIGN_LEFT, .width = 40 }, FONT_BUILTIN_DEBUG_MONO, 90, 140, "Gain");
            rdpq_text_printf(&(rdpq_textparms_t){ .align = ALIGN_RIGHT, .width = 40 }, FONT_BUILTIN_DEBUG_MONO, 190, 140, "Gain");
            rdpq_text_printf(&(rdpq_textparms_t){ .align = ALIGN_LEFT, .width = 40 }, FONT_BUILTIN_DEBUG_MONO, 90, 150, "%s%ld", (gain[0] > 0 ? "+" : ""), gain[0]);
            rdpq_text_printf(&(rdpq_textparms_t){ .align = ALIGN_RIGHT, .width = 40 }, FONT_BUILTIN_DEBUG_MONO, 190, 150, "%s%ld", (gain[1] > 0 ? "+" : ""), gain[1]);
            rdpq_text_printf(&(rdpq_textparms_t){ .align = ALIGN_LEFT, .width = 60 }, FONT_BUILTIN_DEBUG_MONO, 90, 170, "Withdrawn");
            rdpq_text_printf(&(rdpq_textparms_t){ .align = ALIGN_RIGHT, .width = 60 }, FONT_BUILTIN_DEBUG_MONO, 170, 170, "Withdrawn");
            rdpq_text_printf(&(rdpq_textparms_t){ .align = ALIGN_LEFT, .width = 40 }, FONT_BUILTIN_DEBUG_MONO, 90, 180, "%ld", global_state.players[0].withdrawn);
            rdpq_text_printf(&(rdpq_textparms_t){ .align = ALIGN_RIGHT, .width = 40 }, FONT_BUILTIN_DEBUG_MONO, 190, 180, "%ld", global_state.players[1].withdrawn);
            if (global_state.players[0].saved) {
                draw_slot(0, &save_slots[global_state.players[0].idx], true);
            } else {
                draw_slot(0, &global_state.players[0].slot, global_state.players[0].ready);
            }
            if (global_state.players[1].saved) {
                draw_slot(3, &save_slots[global_state.players[1].idx], true);
            } else {
                draw_slot(3, &global_state.players[1].slot, global_state.players[1].ready);
            }
            break;
        }
    }
}


int main(void)
{
    debug_init_isviewer();
    debug_init_usblog();
    
    // Initialize system
	asset_init_compression(2);
    wav64_init_compression(3);
	dfs_init(DFS_DEFAULT_LOCATION);
	rdpq_init();
	joypad_init();
    timer_init();
    audio_init(32000, 8);
    mixer_init(32);
	sram_init();

    // Initialize the random number generator, then call rand() every
    // frame so to get random behavior also in emulators.
    uint32_t seed;
    getentropy(&seed, sizeof(seed));
    srand(seed);
    register_VI_handler((void(*)(void))rand);

    //if (sys_reset_type() == RESET_COLD) {
        // Skippable libdragon logo
        libdragon_logo();
    //}

	// Load assets
    wav64_open(&sfx_blip, "rom:/blip.wav64");
    wav64_open(&sfx_denied, "rom:/denied.wav64");

    room_model = t3d_model_load("rom:/room.t3dm");
    player_model = t3d_model_load("rom:/player.t3dm");
    coin_model = t3d_model_load("rom:/coin.t3dm");

	bg_pattern = sprite_load("rom:/pattern.i8.sprite");
	bg_gradient = sprite_load("rom:/gradient.i8.sprite");
	baochip = sprite_load("rom:/baochip.sprite");
	coin_spr = sprite_load("rom:/coin.sprite");
	lock_spr = sprite_load("rom:/lock.sprite");
	arrows_spr = sprite_load("rom:/arrows.sprite");

    font_halo_dek = rdpq_font_load("rom:/HaloDek.font64");
    rdpq_text_register_font(FONT_HALODEK, font_halo_dek);
    rdpq_font_style(font_halo_dek, 0, &(rdpq_fontstyle_t){.color = RGBA32(0xFF, 0xFF, 0xFF, 0xFF) });

    font_halo_dek_24 = rdpq_font_load("rom:/HaloDek24.font64");
    rdpq_text_register_font(FONT_HALODEK_24, font_halo_dek_24);
    rdpq_font_style(font_halo_dek_24, 0, &(rdpq_fontstyle_t){.color = RGBA32(0xFF, 0xFF, 0xFF, 0xFF) });

    fontbill = rdpq_font_load("rom:/squarewave.font64");
    rdpq_text_register_font(FONT_BILLBOARD, fontbill);

    sprdef_slot.boxcorner = sprite_load("rom:/Box2_Corner.rgba32.sprite");
    sprdef_slot.boxedge = sprite_load("rom:/Box2_Edge.rgba32.sprite");
    sprdef_slot.boxback = sprite_load("rom:/Box_Back.rgba32.sprite");
    sprdef_slot.boxedgesurface = sprite_get_pixels(sprdef_slot.boxedge);
    sprdef_slot.boxbacksurface = sprite_get_pixels(sprdef_slot.boxback);
    sprdef_slot.cornersize = 8;

    sprdef_selected.boxcorner = sprite_load("rom:/Box_Corner.rgba32.sprite");
    sprdef_selected.boxedge = sprite_load("rom:/Box_Edge.rgba32.sprite");
    sprdef_selected.boxback = NULL;
    sprdef_selected.boxedgesurface = sprite_get_pixels(sprdef_selected.boxedge);
    sprdef_selected.cornersize = 8;

    bdef_slot.spr = sprdef_slot;
    bdef_selected.spr = sprdef_selected;
	
	debugf("Resources load OK\n");

	// Setup display and tiny3d
	
	display_init(RESOLUTION_320x240, DEPTH_16_BPP, FB_COUNT, GAMMA_NONE, FILTERS_RESAMPLE_ANTIALIAS);

	debugf("Display init OK\n");

	t3d_init((T3DInitParams){});
	viewport = t3d_viewport_create_buffered(FB_COUNT);
  	rdpq_text_register_font(FONT_BUILTIN_DEBUG_MONO, rdpq_font_load_builtin(FONT_BUILTIN_DEBUG_MONO));

	t3d_vec3_norm(&lightDirVec);

	frameIdx = 0;
	
	debugf("T3D init OK\n");

    setup();
    play_menu_music();


	// Main loop

	while (true) {
		frameIdx = (frameIdx + 1) % FB_COUNT;
		frametime = display_get_delta_time();
		gtime += frametime;

		mixer_try_play();
		joypad_poll();

		// Game loop
        update();

		// Render
		rdpq_attach(display_get(), display_get_zbuf());
		render_3d();
		render_2d();
		rdpq_detach_show();
	}

    return 0;
}