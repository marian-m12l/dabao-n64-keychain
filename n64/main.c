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
    uint32_t data2;
    uint32_t data3;
    // TODO More fields ?
} payload_t;

typedef struct __attribute__((packed)) {
    uint32_t magic;
    // TODO public fields ?
    // TODO Key id ?
    // TODO Cleartext payload CRC ?
    union __attribute__((packed)) { // FIXME Union needed ? just cast to uint8_t* when (de-)ciphering ?
        uint8_t raw[sizeof(payload_t)];
        payload_t payload;
    };
} save_t;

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

static rdpq_font_t *font_halo_dek;
static rdpq_textparms_t textparms = { .align = ALIGN_CENTER, .width = 320, };
static rdpq_textparms_t descparms = { .align = ALIGN_CENTER, .width = 280, .height = 120, .wrap = WRAP_WORD };


static bool paused = false;
static int port_keychain = -1;
player_t player;
save_t save_slots[MAX_SLOTS];

// TODO DEBUG
int cipher_slots[MAX_SLOTS];
int cipher_slots_ok[MAX_SLOTS];
int decipher_slots[MAX_SLOTS];
int decipher_slots_ok[MAX_SLOTS];


static void printGameSave(save_t* gamesave) {
    /*printf("\n");
    printf("0x%08lx\n", gamesave->magic);
    printf("0x%08lx\n", gamesave->payload.magic);
    printf("0x%08lx\n", gamesave->payload.data);
    printf("\n");*/
}

static bool payloadIsValid(save_t* gamesave) {
    return gamesave->payload.magic == PAYLOAD_MAGIC;
}

static bool send_joybus_command(
    int port,
    size_t send_len,
    size_t recv_len,
    const void *send_data,
    void *recv_data
)
{
    // Validate the desired Joybus port offset
    assert((port >= 0) && (port < JOYBUS_PORT_COUNT));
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
    bool ok = send_joybus_command(port_keychain, 17, 16, tx, rx);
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
    bool ok = send_joybus_command(port_keychain, 17, 16, tx, rx);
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
static void init_slots() {
    // TODO Load from SRAM (ciphered) or initialize empty slots ?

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
            // TOOD Should initialize as an EMPTY SLOT
            debugf("Initializing gamesave\n");
            memset(&save_slots[i], 0, sizeof(save_slots[i]));
            save_slots[i].magic = SAVE_MAGIC;
            save_slots[i].payload.magic = PAYLOAD_MAGIC;
            save_slots[i].payload.data = 0x11223344;
            save_slots[i].payload.data2 = i;
            save_slots[i].payload.data3 = i*2;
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
    init_slots();
    init_player();
}
static void update() {
	t3d_viewport_set_projection(&viewport, T3D_DEG_TO_RAD(45.0f), 10.0f, 150.0f);
	t3d_viewport_look_at(&viewport, &camPos, &camTarget, &(T3DVec3){{0,1,0}});

    // TODO Handle joypad, send keychain commands, ...
    // TODO Handle multiple screens: menu, character select, ingame, ...

    // Character slots ?
    //  Limited to 4 slots ?
    //  From sram == locked until deciphered with its key
    //  Create new character --> requires blank key ?
    //  Erase character ? --> requires its key ?
    //  Key only required when unlocking and when creating / saving / locking ?

    // Character creation / edition
    //  Character model from Le tohu-bohu (or choose among multiple models ?)
    //  Adjust primary color
    //  Adjust size X/Y/Z ?

    // Gameplay
    //  ???

    // TODO Display <n> slots (empty / locked / unlocked)
    // TODO Try unlocking all slots when plugging a keychain ?

    // Detect NEWLY PLUGGED keychain(s)
    // Probe controller ports 2-4 to locate keychain
    if (port_keychain == -1) {    // FIXME Should always probe and detect plug/unplug events --> keep list of previously connected keychains per port ?
    JOYPAD_PORT_FOREACH (port)
    {
        if (port != JOYPAD_PORT_1) {
            uint8_t tx[1] = { JOYBUS_COMMAND_ID_IDENTIFY };
            uint8_t rx[3];
            bool ok = send_joybus_command(port, 1, 3, tx, rx);
            if (!ok) {
                debugf("FAILED joybus command 0x%02x\n", tx[0]);
            } else {
                debugf("rx: 0x%02X 0x%02X 0x%02X\n", rx[0], rx[1], rx[2]);
                // Keychain ID is 0xdaba00
                // TODO rx[2] should give the key status (id ? exists or not ?)
                if (rx[0] == 0xda && rx[1] == 0xba && rx[2] == 0x00) {
                    port_keychain = port;
                    // TODO Try do decipher all slots --> fast enough to do immediately ?
                    // TODO Need to identify the keychain uniquely
                    for (int i=0; i<MAX_SLOTS; i++) {
                        if (payloadIsValid(&save_slots[i])) {
                            debugf("Cannot decipher a valid payload\n");
                        } else {
                            decipher_slots[i]++;
                            bool ok = decipher(save_slots[i].raw/*, sizeof(save_slots[i].raw)*/);
                            if (ok) {
                                decipher_slots_ok[i]++;
                            }
                            printGameSave(&save_slots[i]);
                        }
                    }
                }
            }
        }
    }
    }

    joypad_buttons_t pressed = joypad_get_buttons_pressed(JOYPAD_PORT_1);
    if (pressed.a) {
        wav64_play(&sfx_blip, SFX_CHANNEL);
    }
    if (pressed.start) {
        if (port_keychain != -1) {
            // TODO Cipher and save ?
            for (int i=0; i<MAX_SLOTS; i++) {
                if (!payloadIsValid(&save_slots[i])) {
                    debugf("Cannot cipher an invalid payload\n");
                } else {
                    cipher_slots[i]++;
                    bool ok = cipher(save_slots[i].raw/*, sizeof(save_slots[i].raw)*/);
                    if (ok) {
                        cipher_slots_ok[i]++;
                    }
                    printGameSave(&save_slots[i]);
                }
            }

            // Write to SRAM
            sram_write(&save_slots, 0, sizeof(save_slots));
            debugf("Stored into SRAM: %d bytes\n", sizeof(save_slots));
        }
    }
    if (pressed.z) {
        if (port_keychain != -1) {
            // TODO DEBUG Try to decipher all slots
            for (int i=0; i<MAX_SLOTS; i++) {
                if (payloadIsValid(&save_slots[i])) {
                    debugf("Cannot decipher a valid payload\n");
                } else {
                    decipher_slots[i]++;
                    bool ok = decipher(save_slots[i].raw/*, sizeof(save_slots[i].raw)*/);
                    if (ok) {
                        decipher_slots_ok[i]++;
                    }
                    printGameSave(&save_slots[i]);
                }
            }
        }
    }
    if (pressed.d_up) {
        if (!payloadIsValid(&save_slots[0])) {
            debugf("Cannot alter an invalid payload\n");
        } else {
            save_slots[0].payload.data++;
            printGameSave(&save_slots[0]);
        }
    }
    if (pressed.d_down) {
        if (!payloadIsValid(&save_slots[0])) {
            debugf("Cannot alter an invalid payload\n");
        } else {
            save_slots[0].payload.data--;
            printGameSave(&save_slots[0]);
        }
    }

    // TODO Handle player movements
    player.rotation.v[1] = gtime * M_PI/4;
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


// 3D scene render
static void render_3d() {
	t3d_frame_start();
	t3d_viewport_attach(&viewport);

	t3d_screen_clear_color(RGBA32(80, 80, 80, 255));
	t3d_screen_clear_depth();
	
	t3d_light_set_ambient(colorAmbient);
	t3d_light_set_directional(0, colorDir, &lightDirVec);
	t3d_light_set_count(1);

	draw_bg(bg_pattern, bg_gradient, gtime * 4.0f, RGBA32(0xff, 0xaa, 0x66, 0xff));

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
}


// 2D overlay render
static void render_2d() {
	rdpq_sync_pipe();

    rdpq_text_printf(&textparms, FONT_HALODEK, 0, 60, "KEYCHAIN");
    rdpq_text_printf(&textparms, FONT_HALODEK, 0, 100, "DEMO");
    //rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 140, "Press A to detect keychain");

    // TODO Render character slots
    int y = 130;
    static rdpq_textparms_t slotparms = { .align = ALIGN_CENTER, .width = 70, };
    for (int i=0; i<MAX_SLOTS; i++) {
        rdpq_text_printf(&slotparms, FONT_BUILTIN_DEBUG_MONO, 20 + i*70, y, "Slot #%d", i+1);
        // TODO Print public metadata
        rdpq_text_printf(&slotparms, FONT_BUILTIN_DEBUG_MONO, 20 + i*70, y+10, "%s", payloadIsValid(&save_slots[i]) ? "Unlocked" : "Locked");
        rdpq_text_printf(&slotparms, FONT_BUILTIN_DEBUG_MONO, 20 + i*70, y+20, "0x%08lx", save_slots[i].payload.magic);
        //if (payloadIsValid(&save_slots[i])) {
            rdpq_text_printf(&slotparms, FONT_BUILTIN_DEBUG_MONO, 20 + i*70, y+30, "0x%08lx", save_slots[i].payload.data);
            rdpq_text_printf(&slotparms, FONT_BUILTIN_DEBUG_MONO, 20 + i*70, y+40, "%ld", save_slots[i].payload.data2);
            rdpq_text_printf(&slotparms, FONT_BUILTIN_DEBUG_MONO, 20 + i*70, y+50, "%ld", save_slots[i].payload.data3);
            /*rdpq_text_printf(&slotparms, FONT_BUILTIN_DEBUG_MONO, 20 + i*70, y+60, "%p", &save_slots[i].payload);
            rdpq_text_printf(&slotparms, FONT_BUILTIN_DEBUG_MONO, 20 + i*70, y+70, "%d", sizeof(save_slots[i].payload));
            rdpq_text_printf(&slotparms, FONT_BUILTIN_DEBUG_MONO, 20 + i*70, y+80, "%p", save_slots[i].raw);
            rdpq_text_printf(&slotparms, FONT_BUILTIN_DEBUG_MONO, 20 + i*70, y+90, "%d", sizeof(save_slots[i].raw));*/
            rdpq_text_printf(&slotparms, FONT_BUILTIN_DEBUG_MONO, 20 + i*70, y+60, "c: %d/%d", cipher_slots_ok[i], cipher_slots[i]);
            rdpq_text_printf(&slotparms, FONT_BUILTIN_DEBUG_MONO, 20 + i*70, y+70, "d: %d/%d", decipher_slots_ok[i], decipher_slots[i]);
        //}
    }

    rdpq_text_printf(&descparms, FONT_BUILTIN_DEBUG_MONO, 20, 225, "port_keychain: %d", port_keychain);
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

    if (sys_reset_type() == RESET_COLD) {
        // Skippable libdragon logo
        libdragon_logo();

        // TODO Powered by Dabao ?
    }

	// Load assets
    wav64_open(&sfx_blip, "rom:/blip.wav64");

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

    /*

	//display_init(RESOLUTION_320x240, DEPTH_32_BPP, 2, GAMMA_NONE, ANTIALIAS_RESAMPLE);
	console_init();

	printf("Dabao Keychain ROM\n\n");
	console_render();

	// Read from SRAM
    save_t gamesave;
	data_cache_hit_writeback_invalidate(&gamesave, sizeof(gamesave));
	sram_read(&gamesave, 0, sizeof(gamesave));

    printf("gamesave.magic.magic=0x%08lx\n", gamesave.magic);
    if (gamesave.magic == SAVE_MAGIC) {
        // Loaded successfully
        printf("FOUND game save\n");
        // Ciphered payload
        printGameSave(&gamesave);
    } else {
        printf("Initializing gamesave\n");
        memset(&gamesave, 0, sizeof(gamesave));
        gamesave.magic = SAVE_MAGIC;
        gamesave.payload.magic = PAYLOAD_MAGIC;
        gamesave.payload.data = 0x11223344;
        printGameSave(&gamesave);
    }

	while (true) {
		joypad_poll();
        joypad_buttons_t pressed = joypad_get_buttons_pressed(JOYPAD_PORT_1);

        if (pressed.a) {
            // Probe controller ports 2-4 to locate keychain
            JOYPAD_PORT_FOREACH (port)
            {
                if (port != JOYPAD_PORT_1) {
                    uint8_t tx[1] = { JOYBUS_COMMAND_ID_IDENTIFY };
                    uint8_t rx[3];
                    bool ok = send_joybus_command(port, 1, 3, tx, rx);
                    if (!ok) {
                        printf("FAILED joybus command 0x%02x\n", tx[0]);
                    } else {
                        printf("rx: 0x%02X 0x%02X 0x%02X\n", rx[0], rx[1], rx[2]);
                        // Keychain ID is 0xdaba00
                        // TODO rx[2] should give the key status (id ? exists or not ?)
                        if (rx[0] == 0xda && rx[1] == 0xba && rx[2] == 0x00) {
                            port_keychain = port;
                            printf("Keychain port #%d\n", port);
                        }
                    }
                }
            }
            printf("\n");
		}

        if (pressed.b) {
            if (port_keychain != -1) {
                printf("Generate new key\n");
                uint8_t tx[1] = { 0xda };
                uint8_t rx[1];
                bool ok = send_joybus_command(port_keychain, 1, 1, tx, rx);
                if (!ok) {
                    printf("FAILED joybus command 0x%02x\n", tx[0]);
                } else {
                    printf("rx: 0x%02X\n", rx[0]);
                }
            }
        }

        if (pressed.c_right) {
            if (port_keychain != -1) {
                if (!payloadIsValid(&gamesave)) {
                    printf("Cannot cipher an invalid payload\n");
                } else {
                    // Cipher
                    uint8_t tx[17];
                    tx[0] = 0xba;
                    memcpy(&tx[1], gamesave.raw, sizeof(gamesave.raw));
                    uint8_t rx[16];
                    bool ok = send_joybus_command(port_keychain, 17, 16, tx, rx);
                    if (!ok) {
                        printf("FAILED joybus command 0x%02x\n", tx[0]);
                    } else {
                        printf("rx: 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X\n", rx[0], rx[1], rx[2], rx[3], rx[4], rx[5], rx[6], rx[7]);
                        printf("rx: 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X\n", rx[8], rx[9], rx[10], rx[11], rx[12], rx[13], rx[14], rx[15]);
                        memcpy(gamesave.raw, rx, sizeof(rx));
                        printf("Ciphered payload: %d bytes\n", sizeof(rx));
                        printGameSave(&gamesave);
                    }
                }
            }
        }

        if (pressed.c_left) {
            if (port_keychain != -1) {
                if (payloadIsValid(&gamesave)) {
                    printf("Cannot decipher a valid payload\n");
                } else {
                    // Decipher
                    uint8_t tx[17];
                    tx[0] = 0xab;
                    memcpy(&tx[1], gamesave.raw, sizeof(gamesave.raw));
                    uint8_t rx[16];
                    bool ok = send_joybus_command(port_keychain, 17, 16, tx, rx);
                    if (!ok) {
                        printf("FAILED joybus command 0x%02x\n", tx[0]);
                    } else {
                        printf("rx: 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X\n", rx[0], rx[1], rx[2], rx[3], rx[4], rx[5], rx[6], rx[7]);
                        printf("rx: 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X\n", rx[8], rx[9], rx[10], rx[11], rx[12], rx[13], rx[14], rx[15]);
                        memcpy(gamesave.raw, rx, sizeof(rx));
                        printf("Deciphered payload: %d bytes\n", sizeof(rx));
                        printGameSave(&gamesave);
                    }
                }
            }
        }

        if (pressed.c_up) {
            if (port_keychain != -1) {
                if (payloadIsValid(&gamesave)) {
                    printf("Cannot write a valid payload\n");
                } else {
                    // Write to SRAM
                    data_cache_hit_writeback_invalidate(&gamesave, sizeof(gamesave));
                    sram_write(&gamesave, 0, sizeof(gamesave));
                    printf("Stored into SRAM: %d bytes\n", sizeof(gamesave));
                    printGameSave(&gamesave);
                }
            }
        }

        if (pressed.c_down) {
            if (port_keychain != -1) {
                // Read from SRAM
                data_cache_hit_writeback_invalidate(&gamesave, sizeof(gamesave));
                sram_read(&gamesave, 0, sizeof(gamesave));
                printf("Loaded from SRAM: %d bytes\n", sizeof(gamesave));
                printGameSave(&gamesave);
            }
        }

        if (pressed.d_up) {
            if (!payloadIsValid(&gamesave)) {
                printf("Cannot alter an invalid payload\n");
            } else {
                gamesave.payload.data++;
                printGameSave(&gamesave);
            }
        }

        if (pressed.d_down) {
            if (!payloadIsValid(&gamesave)) {
                printf("Cannot alter an invalid payload\n");
            } else {
                gamesave.payload.data--;
                printGameSave(&gamesave);
            }
        }
	}*/
}