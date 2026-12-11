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

#define T3D_MODEL_SCALE (64)
#define PLAYER_SCALE (0.2f)

#define FB_COUNT (3)
#define MUSIC_CHANNEL (4)
#define SFX_CHANNEL (2)
#define FONT_HALODEK (2)

#define SAVE_MAGIC (0xdaba0064)
#define PAYLOAD_MAGIC (0x64daba00)

#define MAX_SLOTS (4)

// TODO Add CRC to payload ? public metadata ?

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t data;
    uint32_t coins;
    uint32_t data3; // TODO withdrawn ?
    // TODO More fields ?
} payload_t;

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint8_t key_id;
    // TODO public fields ?
    // TODO Key id ?
    // TODO Cleartext payload CRC ?
    union __attribute__((packed)) { // FIXME Union needed ? just cast to uint8_t* when (de-)ciphering ?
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
    bool hidden;
    color_t color;
    T3DSkeleton skel;
    T3DAnim anim_idle;
    T3DAnim anim_walk;
    T3DAnim anim_act;
    T3DAnim anim_attack;
    T3DAnim anim_hurt;
    T3DAnim anim_win;
    T3DAnim anim_lose;
    float speed;
    float action_playing_time;
    float attack_playing_time;
    float hurt_playing_time;
} player_t;

static T3DViewport viewport;
static T3DVec3 camPos = {{ 0.0f, 70.0f, 120.0f }};
static T3DVec3 camTarget = {{0,0,0}};
static uint8_t colorAmbient[4] = {80, 80, 100, 0xFF};
static uint8_t colorDir[4]     = {0xEE, 0xAA, 0xAA, 0xFF};
static T3DVec3 lightDirVec = {{-1.0f, 1.0f, 1.0f}};
static int frameIdx = 0;
static float frametime;
static float gtime;

static T3DModel* player_model;

static sprite_t* bg_pattern;
static sprite_t* bg_gradient;

static xm64player_t music;
static wav64_t sfx_blip;
static wav64_t sfx_denied;

static rdpq_font_t *font_halo_dek;
static rdpq_textparms_t textparms = { .align = ALIGN_CENTER, .width = 320, };
static rdpq_textparms_t descparms = { .align = ALIGN_CENTER, .width = 280, .height = 120, .wrap = WRAP_WORD };


static bool paused = false;
static int port_keychain = -1;
static player_t player;
static slot_t save_slots[MAX_SLOTS];

// TODO DEBUG
static int cipher_slots[MAX_SLOTS];
static int cipher_slots_ok[MAX_SLOTS];
static int decipher_slots[MAX_SLOTS];
static int decipher_slots_ok[MAX_SLOTS];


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
    // TODO selected players, positions, coins, ...
    uint8_t key_id;
    int player;
    int cursor;
    selected_player_t players[2];
    uint32_t remaining;
    uint32_t spawned;
} global_state_t;

static global_state_t global_state;


static void printGameSave(slot_t* slot) {
    /*printf("\n");
    printf("0x%08lx\n", gamesave->magic);
    printf("0x%08lx\n", gamesave->payload.magic);
    printf("0x%08lx\n", gamesave->payload.data);
    printf("\n");*/
}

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

    // TODO Handle errors !!
    return (output[port+1] & 0xc0) == 0;
}

// TODO Add random IV ?

static bool cipher(uint8_t* data/* FIXME Length always 16 ? need to split chunks ?, size_t len*/) {
    // TODO Split in blocks
    // TODO Handle padding

    // Mock
    /*for (int i=0; i<16; i++) {
        data[i] = data[i] ^ 0xff;
    }
    return true;*/

    // Cipher --> TODO WITH KEY ASSIGNED TO SLOT ?! --> should cipher/save after each change to the character slot ? IN EDIT VIEW ONLY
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
    // Mock
    /*for (int i=0; i<16; i++) {
        data[i] = data[i] ^ 0xff;
    }
    return true;*/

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
            // Ciphered payload
            printGameSave(&save_slots[i]);
        } else {
            // Initialize empty slot
            debugf("Initializing empty slot\n");
            memset(&save_slots[i], 0, sizeof(save_slots[i]));
            save_slots[i].magic = SAVE_MAGIC;
            save_slots[i].key_id = 0;
            printGameSave(&save_slots[i]);
        }
    }
}
static void init_player() {

    player.w = 1.42f * PLAYER_SCALE * T3D_MODEL_SCALE;
    player.h = player.w;    // Player is expected to be a square for collisions and pathfinding
    player.max_y = 3.60f * PLAYER_SCALE * T3D_MODEL_SCALE;
    player.scale = (T3DVec3){{PLAYER_SCALE, PLAYER_SCALE, PLAYER_SCALE}};
    player.rotation = (T3DVec3){{0, M_PI/4, 0}};
    player.position = (T3DVec3){{0, 0, 0}};
    player.direction = (T3DVec3){{0, 0, 0}};
    player.model = player_model;
    player.mat_fp = malloc_uncached(sizeof(T3DMat4FP));
    player.skel = t3d_skeleton_create(player.model);
    player.anim_idle = t3d_anim_create(player.model, "Action_Base");
    t3d_anim_attach(&player.anim_idle, &player.skel);
    player.anim_walk = t3d_anim_create(player.model, "Action_Marche");
    t3d_anim_attach(&player.anim_walk, &player.skel);
    t3d_anim_set_playing(&player.anim_walk, false);
    player.anim_act = t3d_anim_create(player.model, "Action_Act");
    t3d_anim_attach(&player.anim_act, &player.skel);
    t3d_anim_set_looping(&player.anim_act, false);
    t3d_anim_set_playing(&player.anim_act, false);
    player.anim_attack = t3d_anim_create(player.model, "Action_Attack");
    t3d_anim_attach(&player.anim_attack, &player.skel);
    t3d_anim_set_looping(&player.anim_attack, false);
    t3d_anim_set_playing(&player.anim_attack, false);
    player.anim_hurt = t3d_anim_create(player.model, "Action_Hurt");
    t3d_anim_attach(&player.anim_hurt, &player.skel);
    t3d_anim_set_looping(&player.anim_hurt, false);
    t3d_anim_set_playing(&player.anim_hurt, false);
    player.anim_win = t3d_anim_create(player.model, "Action_Win");
    t3d_anim_attach(&player.anim_win, &player.skel);
    player.anim_lose = t3d_anim_create(player.model, "Action_Lose");
    t3d_anim_attach(&player.anim_lose, &player.skel);
    player.color = RGBA32(255, 0, 0, 255);  // TODO User should select its color ?! --> don't store in rspq block ?! or renew it when changing color ?
    t3d_mat4fp_from_srt_euler(player.mat_fp, player.scale.v, player.rotation.v, player.position.v);
    rspq_block_begin();
        t3d_matrix_push(player.mat_fp);
        rdpq_set_prim_color(player.color);
        t3d_model_draw_skinned(player.model, &player.skel);
        t3d_matrix_pop(1);
    player.dpl = rspq_block_end();
    player.speed = 0.0f;
    player.action_playing_time = 0;
    player.attack_playing_time = 0;
    player.hurt_playing_time = 0;
    player.hidden = false;
}
static void setup() {
    init_global_state();

    init_slots();
    init_player();
}
static void update() {
    // TODO During scene setup / state transition ?
	t3d_viewport_set_projection(&viewport, T3D_DEG_TO_RAD(45.0f), 10.0f, 150.0f);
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
                    // TODO If key is empty, need to initialize it --> ask for confirmation ? game_state = P1_INIT_KEY
                    // TODO Should find an unused id (based on public metadata from save slots)
                    if (global_state.key_id == 0) {
                        global_state.game_state++;  // PLAYER_n_INIT_KEY
                        wav64_play(&sfx_blip, SFX_CHANNEL);
                    } else {
                        if (global_state.player > 0 && global_state.key_id == global_state.players[0].slot.key_id) {
                            // TODO FAIL / ERROR MESSAGE
                            wav64_play(&sfx_denied, SFX_CHANNEL);
                        } else {
                            // TODO Try do decipher all slots? Only those marked with the key id ? ONLY IF KEY ID != 0
                            for (int i=0; i<MAX_SLOTS; i++) {
                                // TODO Ignore empty slots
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
            // TODO Add a way to decipher slots in ares
            if (pressed[global_state.player].start) {
                if (held[global_state.player].b) {
                    global_state.key_id = 0;
                    global_state.game_state++;  // PLAYER_n_INIT_KEY
                } else {
                    global_state.key_id = 1;
                    for (int i=0; i<MAX_SLOTS; i++) {
                        // TODO Ignore empty slots
                        if (!slotIsEmpty(&save_slots[i]) && !payloadIsValid(&save_slots[i]) && save_slots[i].key_id == global_state.key_id) {
                            decipher_mock(save_slots[i].raw);
                        }
                    }
                    global_state.game_state += 2;   // PLAYER_n_SELECT
                }
                wav64_play(&sfx_blip, SFX_CHANNEL);
            }
            break;
        }
        case PLAYER_1_INIT_KEY:
        case PLAYER_2_INIT_KEY: {
            if (pressed[global_state.player].start) {
                // Generate a random unique key id
                do {
                    global_state.key_id = 1 + rand() % 0xff;
                } while (!keyIsUnique(global_state.key_id));
                // TODO Init new key
                debugf("Generate new key\n");
                uint8_t tx[2] = { 0xda, global_state.key_id };
                uint8_t rx[1];
                bool ok = send_joybus_command(2, 1, tx, rx);
                if (ok) {
                    debugf("rx: 0x%02X\n", rx[0]);
                    if (rx[0] != 0x00) {
                        debugf("Failed to generate key\n");
                    } else {
                        global_state.game_state++;  // PLAYER_n_SELECT;
                        wav64_play(&sfx_blip, SFX_CHANNEL);
                    }
                } else {
                    // TODO Add a way to move on in ares
                    global_state.game_state++;  // PLAYER_n_SELECT;
                    wav64_play(&sfx_blip, SFX_CHANNEL);
                }
            }
            break;
        }
		case PLAYER_1_SELECT:
        case PLAYER_2_SELECT: {
            // TODO Move selection cursor
            if (pressed[global_state.player].d_up) {
                global_state.cursor++;
                if (global_state.cursor > MAX_SLOTS - 1) {
                    global_state.cursor = 0;
                }
            }
            if (pressed[global_state.player].d_down) {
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
            // TODO Erase key and all related slots
            if (pressed[global_state.player].b && held[global_state.player].z) {
                for (int i=0; i<MAX_SLOTS; i++) {
                    // TODO Ignore empty/ciphered slots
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
                if (ok) {
                    debugf("rx: 0x%02X\n", rx[0]);
                    if (rx[0] != 0x00) {
                        debugf("Failed to erase key\n");
                    } else {
                        global_state.game_state--;  // PLAYER_n_INIT_KEY
                        // TODO SFX ?? wav64_play(&sfx_blip, SFX_CHANNEL);
                    }
                } else {
                    // TODO Add a way to move on in ares

                    global_state.game_state--;  // PLAYER_n_INIT_KEY
                    // TODO SFX ?? wav64_play(&sfx_blip, SFX_CHANNEL);
                }
            }
            // TODO On selection, copy existing slot into p1_active_slot (or initialize it empty)
            if (pressed[global_state.player].start) {
                int i = global_state.cursor;
                // TODO Initialize an empty slot ?
                if (slotIsEmpty(&save_slots[i])) {
                    save_slots[i].key_id = global_state.key_id;
                    save_slots[i].payload.magic = PAYLOAD_MAGIC;
                    // TODO memset? TODO Function to initialize empty slot ?
                    save_slots[i].payload.data = 0;
                    save_slots[i].payload.coins = 10;   // 10 free coins when creating a slot --> need to forbid playing against a slot using the same key !!!
                    save_slots[i].payload.data3 = 0;
                }
                // TODO Reject locked slots
                if (!payloadIsValid(&save_slots[i])) {
                    wav64_play(&sfx_denied, SFX_CHANNEL);
                } else {
                    // TODO Copy to active player slot
                    global_state.players[global_state.player].idx = global_state.cursor;
                    memcpy(&global_state.players[global_state.player].slot, &save_slots[i], sizeof(save_slots[i]));
                    global_state.cursor = 0;
                    global_state.game_state++;  // PLAYER_n_EDIT;
                    wav64_play(&sfx_blip, SFX_CHANNEL);
                }
            }
            break;
        }
		case PLAYER_1_EDIT:
        case PLAYER_2_EDIT: {
            // TODO Adjust payload in p1_active_slot
            // TODO On validation, copy to save_slot
            // TODO On validation, cipher all open slots (deciphered or created)
            // TODO game_state = P1_REMOVE_KEYCHAIN

            // TODO Edit cosmetics ?
            if (pressed[global_state.player].d_right) {
                global_state.players[global_state.player].slot.payload.data++;
            }
            if (pressed[global_state.player].d_left) {
                global_state.players[global_state.player].slot.payload.data--;
            }

            // TODO Display coins and chose to withdraw coins TO BE SUBTRACTED IMMEDIATELY AND STORED IN SRAM
            if (pressed[global_state.player].d_up && global_state.players[global_state.player].withdrawn < global_state.players[global_state.player].slot.payload.coins) {
                global_state.players[global_state.player].withdrawn++;
            }
            if (pressed[global_state.player].d_down && global_state.players[global_state.player].withdrawn > 0) {
                global_state.players[global_state.player].withdrawn--;
            }

            // TODO Add a way to cipher slots in ares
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
                        // TODO Should find an unused id (based on public metadata from save slots)
                        // TODO Try do decipher all slots? Only those marked with the key id ? ONLY IF KEY ID != 0
                        for (int i=0; i<MAX_SLOTS; i++) {
                            // TODO Ignore empty/ciphered slots
                            if (!slotIsEmpty(&save_slots[i]) && payloadIsValid(&save_slots[i]) && save_slots[i].key_id == global_state.key_id) {
                                // TODO Should make a copy of payload
                                bool ok = cipher(save_slots[i].raw);
                                // TODO Should handle payload magic comparison here instead of within decipher()
                                // TODO Retry mechanism ?
                            }
                        }
                    } else {
                        // TODO Add a way to decipher slots in ares
                        for (int i=0; i<MAX_SLOTS; i++) {
                            // TODO Ignore empty/ciphered slots
                            if (!slotIsEmpty(&save_slots[i]) && payloadIsValid(&save_slots[i]) && save_slots[i].key_id == global_state.key_id) {
                                cipher_mock(save_slots[i].raw);
                            }
                        }
                    }
                }
                // Write to SRAM
                sram_write(&save_slots, 0, sizeof(save_slots));
                global_state.game_state++;  // PLAYER_n_DONE;
                wav64_play(&sfx_blip, SFX_CHANNEL);
            }
            break;
        }
        case PLAYER_1_DONE:
        case PLAYER_2_DONE: {
            uint8_t tx[1] = { JOYBUS_COMMAND_ID_IDENTIFY };
            uint8_t rx[3];
            bool ok = send_joybus_command(1, 3, tx, rx);
            if (!ok) {
                global_state.game_state++;  // PLAYER_2_KEYCHAIN or SETUP_SCREEN
                global_state.player++;
                wav64_play(&sfx_blip, SFX_CHANNEL);
            }
            // TODO Add a way to go on in ares
            if (pressed[global_state.player].start) {
                global_state.game_state++;  // PLAYER_2_KEYCHAIN or SETUP_SCREEN
                global_state.player++;
                wav64_play(&sfx_blip, SFX_CHANNEL);
            }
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
            global_state.remaining = (global_state.players[0].bet + global_state.players[1].bet) / 5;
            if (global_state.players[0].ready && global_state.players[1].ready) {
                global_state.game_state = IN_GAME;
                // TODO Add bonus coins depending on bet?
                global_state.remaining += global_state.players[0].bet + global_state.players[1].bet;
                global_state.players[0].ready = false;
                global_state.players[1].ready = false;
            }
            break;
        }
		case IN_GAME: {
            // TODO Player movements + coins spawn
            for (int i=0; i<2; i++) {
                if (pressed[i].a && global_state.spawned > 0) {
                    global_state.players[i].collected++;
                    global_state.spawned--;
                }
            }
            // TODO Random spawn
            // FIXME MAX_SPAWN 10 coins at once ?
            if (global_state.remaining > 0 && global_state.spawned < 10 && (rand() % 100) > 96) {
                global_state.spawned++;
                global_state.remaining--;
            }
            if (global_state.remaining == 0 && global_state.spawned == 0) {
                global_state.game_state = RESULT_SCREEN;
                global_state.players[0].withdrawn += global_state.players[0].collected - global_state.players[0].bet;
                global_state.players[1].withdrawn += global_state.players[1].collected - global_state.players[1].bet;
            }
            break;
        }
		case RESULT_SCREEN: {
            // FIXME Need to re-plug per-player keychains ??
            // TODO Write to SRAM !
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
                            // TODO Cipher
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
            // TODO Both players press A to play another round ? back to setup screen ?
            for (int i=0; i<2; i++) {
                if (pressed[i].a && !global_state.players[0].saved && !global_state.players[1].saved) {
                    global_state.players[i].ready = true;
                }
            }
            if (global_state.players[0].ready && global_state.players[1].ready) {
                global_state.game_state = SETUP_SCREEN;
                for (int i=0; i<2; i++) {
                    global_state.players[i].ready = false;
                    global_state.players[i].bet = 0;
                    global_state.players[i].collected = 0;
                }
            }
            // TODO Then back to title screen ?
            if (pressed[0].start && global_state.players[0].saved && global_state.players[1].saved) {
                // TODO reinit all
                init_global_state();
            }
            break;
        }
    }

/*
    // Character creation / edition
    //  Character model from Le tohu-bohu (or choose among multiple models ?)
    //  Adjust primary color
    //  Adjust size X/Y/Z ?

    // TODO Handle player movements
    player.rotation.v[1] = gtime * M_PI/4;
*/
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

static void draw_slot(int i, slot_t* slot) {
    int y = 140;
    static rdpq_textparms_t slotparms = { .align = ALIGN_CENTER, .width = 70, };
    rdpq_text_printf(&slotparms, FONT_BUILTIN_DEBUG_MONO, 20 + i*70, y, "Slot #%d", i+1);
    rdpq_text_printf(&slotparms, FONT_BUILTIN_DEBUG_MONO, 20 + i*70, y+10, "Key #%d", slot->key_id);
    if (slotIsEmpty(slot)) {
        rdpq_text_printf(&slotparms, FONT_BUILTIN_DEBUG_MONO, 20 + i*70, y+20, "EMPTY");
    } else {
        rdpq_text_printf(&slotparms, FONT_BUILTIN_DEBUG_MONO, 20 + i*70, y+20, "%s", payloadIsValid(slot) ? "Unlocked" : "Locked");
        rdpq_text_printf(&slotparms, FONT_BUILTIN_DEBUG_MONO, 20 + i*70, y+30, "0x%08lx", slot->payload.magic);
        if (payloadIsValid(slot)) {
            rdpq_text_printf(&slotparms, FONT_BUILTIN_DEBUG_MONO, 20 + i*70, y+40, "0x%08lx", slot->payload.data);
            rdpq_text_printf(&slotparms, FONT_BUILTIN_DEBUG_MONO, 20 + i*70, y+50, "%ld", slot->payload.coins);
            rdpq_text_printf(&slotparms, FONT_BUILTIN_DEBUG_MONO, 20 + i*70, y+60, "%ld", slot->payload.data3);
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
	    draw_bg(bg_pattern, bg_gradient, gtime * 4.0f, RGBA32(0xff, 0xaa, 0x66, 0xff));
    }
/*
    if (player.speed > 0.0f) {
        t3d_anim_set_playing(&player.anim_walk, true);
        t3d_anim_set_playing(&player.anim_idle, false);
        t3d_anim_set_speed(&player.anim_walk, player.speed/3.0f + 0.15f);
        t3d_anim_update(&player.anim_walk, frametime);
    } else {
        t3d_anim_set_playing(&player.anim_idle, true);
        t3d_anim_set_playing(&player.anim_walk, false);
        t3d_anim_update(&player.anim_idle, frametime);
    }
    t3d_skeleton_update(&player.skel);
    t3d_mat4fp_from_srt_euler(player.mat_fp, player.scale.v, player.rotation.v, player.position.v);
    rspq_block_run(player.dpl);
*/
}


// 2D overlay render
static void render_2d() {
	rdpq_sync_pipe();

	switch (global_state.game_state) {
		case TITLE_SCREEN: {
            rdpq_text_printf(&textparms, FONT_HALODEK, 0, 60, "KEYCHAIN");
            rdpq_text_printf(&textparms, FONT_HALODEK, 0, 100, "DEMO");
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 140, "Press START");
            break;
        }
		case PLAYER_1_KEYCHAIN:
        case PLAYER_2_KEYCHAIN: {
            rdpq_text_printf(&textparms, FONT_HALODEK, 0, 60, "P%d INSERT KEYCHAIN", global_state.player + 1);
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 110, "Plug your keychain in port 4");
            // TODO Display all slots (ciphered, empty)
            for (int i=0; i<MAX_SLOTS; i++) {
                draw_slot(i, &save_slots[i]);
            }
            break;
        }
		case PLAYER_1_INIT_KEY:
        case PLAYER_2_INIT_KEY: {
            rdpq_text_printf(&textparms, FONT_HALODEK, 0, 60, "P%d INIT KEY", global_state.player + 1);
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 110, "Confirm?");
            break;
        }
		case PLAYER_1_SELECT:
        case PLAYER_2_SELECT: {
            rdpq_text_printf(&textparms, FONT_HALODEK, 0, 60, "P%d SELECT", global_state.player + 1);
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 90, "Select your character");
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 100, "Cursor: %d", global_state.cursor);
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 110, "Key ID: %d", global_state.key_id);
            // TODO Display all slots (ciphered, deciphered, empty)
            for (int i=0; i<MAX_SLOTS; i++) {
                draw_slot(i, &save_slots[i]);
                // TODO Draw selection cursor
            }
            break;
        }
		case PLAYER_1_EDIT:
        case PLAYER_2_EDIT: {
            rdpq_text_printf(&textparms, FONT_HALODEK, 0, 60, "P%d EDIT", global_state.player + 1);
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 90, "Selected: %d", global_state.players[global_state.player].idx);
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 100, "Withdraw: %ld/%ld", global_state.players[global_state.player].withdrawn, global_state.players[global_state.player].slot.payload.coins);
            // TODO Draw selected character + adjustable settings
            draw_slot(global_state.players[global_state.player].idx, &global_state.players[global_state.player].slot);
            break;
        }
		case PLAYER_1_DONE:
        case PLAYER_2_DONE: {
            rdpq_text_printf(&textparms, FONT_HALODEK, 0, 60, "P%d DONE", global_state.player + 1);
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 110, "Unplug keychain from port 4");
            break;
        }
		case SETUP_SCREEN: {
            rdpq_text_printf(&textparms, FONT_HALODEK, 0, 60, "GAME SETTINGS");
            // TODO Display selected characters + coins bet
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 90, "Bet P1: %ld/%ld", global_state.players[0].bet, global_state.players[0].withdrawn);
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 100, "Bet P2: %ld/%ld", global_state.players[1].bet, global_state.players[1].withdrawn);
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 110, "Bonus: %ld", global_state.remaining);
            // TODO Draw selected characters + adjustable settings
            draw_slot(global_state.players[0].idx, &global_state.players[0].slot);
            draw_slot(global_state.players[1].idx, &global_state.players[1].slot);
            break;
        }
		case IN_GAME: {
            // TODO T3D scene (see Le tohu-bohu)
            rdpq_text_printf(&textparms, FONT_HALODEK, 0, 60, "IN GAME");
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 110, "Remaining: %ld", global_state.remaining);
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 120, "Spawned: %ld", global_state.spawned);
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 130, "P1: %ld", global_state.players[0].collected);
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 140, "P2: %ld", global_state.players[1].collected);
            break;
        }
		case RESULT_SCREEN: {
            rdpq_text_printf(&textparms, FONT_HALODEK, 0, 60, "RESULTS");
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 110, (global_state.players[0].saved && global_state.players[1].saved) ? "Press START to go back to main menu" : "Plug your keychains in port 4");
            if (!global_state.players[0].saved && !global_state.players[1].saved) {
                rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 120, "Or both players press A to bet again");
            }
            // TODO Display coins won + new totals
            int32_t gain[] = {
                global_state.players[0].collected - global_state.players[0].bet,
                global_state.players[1].collected - global_state.players[1].bet
            };
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 130, "P1: %ld (gain: %ld) [collected %ld] Saved? %d", global_state.players[0].withdrawn, gain[0], global_state.players[0].collected, global_state.players[0].saved);
            rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 140, "P2: %ld (gain: %ld) [collected %ld] Saved? %d", global_state.players[1].withdrawn, gain[1], global_state.players[1].collected, global_state.players[1].saved);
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

    if (sys_reset_type() == RESET_COLD) {
        // Skippable libdragon logo
        libdragon_logo();

        // TODO Powered by Dabao ?
    }

	// Load assets
    wav64_open(&sfx_blip, "rom:/blip.wav64");
    wav64_open(&sfx_denied, "rom:/denied.wav64");

    player_model = t3d_model_load("rom:/player.t3dm");

	bg_pattern = sprite_load("rom:/pattern.i8.sprite");
	bg_gradient = sprite_load("rom:/gradient.i8.sprite");

    font_halo_dek = rdpq_font_load("rom:/HaloDek.font64");
    rdpq_text_register_font(FONT_HALODEK, font_halo_dek);
    rdpq_font_style(font_halo_dek, 0, &(rdpq_fontstyle_t){.color = RGBA32(0xFF, 0xFF, 0xFF, 0xFF) });
	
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
        if (!paused) {
            update();
        }

		// Render
		rdpq_attach(display_get(), display_get_zbuf());
		render_3d();
		render_2d();
		rdpq_detach_show();
	}

    return 0;
}