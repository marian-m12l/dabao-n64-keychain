#include <string.h>
#include <stdint.h>
#include <libdragon.h>

#include "../shared/joybus.h"


#define SAVE_MAGIC (0xdaba0064)
#define PAYLOAD_MAGIC (0x64daba00)

typedef struct __attribute__((packed)) {
    uint32_t magic;
    // TODO public fields ?
    union __attribute__((packed)) {
        uint8_t raw[16];
        struct __attribute__((packed)) {
            uint32_t magic;
            uint32_t data;
            uint32_t data2;
            uint32_t data3;
            // TODO More fields ?
        } payload;
    };
} save_t;

static void printGameSave(save_t* gamesave) {
    printf("\n");
    printf("0x%08lx\n", gamesave->magic);
    printf("0x%08lx\n", gamesave->payload.magic);
    printf("0x%08lx\n", gamesave->payload.data);
    printf("\n");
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

int port_keychain = -1;

int main(void)
{
	sram_init();

	display_init(RESOLUTION_320x240, DEPTH_32_BPP, 2, GAMMA_NONE, ANTIALIAS_RESAMPLE);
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

    joypad_init();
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
	}
}