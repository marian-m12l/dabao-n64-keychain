#include <string.h>
#include <stdint.h>
#include <libdragon.h>

#include "../shared/joybus.h"

int port_keychain = -1;
uint8_t buffer[17];
bool ciphered = false;

int main(void)
{
	display_init(RESOLUTION_320x240, DEPTH_32_BPP, 2, GAMMA_NONE, ANTIALIAS_RESAMPLE);
	console_init();

	printf("Dabao Keychain ROM\n\n");
	console_render();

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
                    joybus_exec_cmd(port, 1, 3, tx, rx);
                    printf("rx: 0x%02X 0x%02X 0x%02X\n", rx[0], rx[1], rx[2]);
                    // Keychain ID is 0xdaba00
                    if (rx[0] == 0xda && rx[1] == 0xba && rx[2] == 0x00) {
                        port_keychain = port;
                        printf("Keychain port #%d\n", port);
                    }
                }
            }
            printf("\n");
		}

        if (pressed.b) {
            // TODO Send commands to keychain: generate key, cipher, decipher
            if (port_keychain != -1) {
                printf("TODO Generate key, cipher, decipher, ...\n");
                uint8_t tx[1] = { 0xda };
                uint8_t rx[4];
                joybus_exec_cmd(port_keychain, 1, 4, tx, rx);
                printf("rx: 0x%02X 0x%02X 0x%02X 0x%02X\n", rx[0], rx[1], rx[2], rx[3]);
            }
        }

        if (pressed.z) {
            // TODO Send commands to keychain: cipher, decipher
            if (port_keychain != -1) {
                if (ciphered) {
                    printf("Decipher, ...\n");
                    // TODO Send / receive 32 bytes ??
                    uint8_t rx[16];
                    joybus_exec_cmd(port_keychain, 17, 16, buffer, rx);
                    printf("rx: 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X\n", rx[0], rx[1], rx[2], rx[3], rx[4], rx[5], rx[6], rx[7]);
                    printf("rx: 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X\n", rx[8], rx[9], rx[10], rx[11], rx[12], rx[13], rx[14], rx[15]);
                    ciphered = false;
                } else {
                    printf("Cipher, ...\n");
                    // TODO Send / receive 32 bytes ??
                    uint8_t tx[17] = { 0xba,
                        0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88,
                        0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08
                    };
                    uint8_t rx[16];
                    joybus_exec_cmd(port_keychain, 17, 16, tx, rx);
                    printf("rx: 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X\n", rx[0], rx[1], rx[2], rx[3], rx[4], rx[5], rx[6], rx[7]);
                    printf("rx: 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X 0x%02X\n", rx[8], rx[9], rx[10], rx[11], rx[12], rx[13], rx[14], rx[15]);
                    buffer[0] = 0xab;
                    memcpy(&buffer[1], rx, 16);
                    ciphered = true;
                }
            }
        }
	}
}