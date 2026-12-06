#pragma once

#include <stdint.h>


#define JOYBUS_COMMAND_ID_RESET (0xff)
#define JOYBUS_COMMAND_ID_IDENTIFY (0x00)
#define JOYBUS_COMMAND_ID_KEYCHAIN_INIT (0xda)
#define JOYBUS_COMMAND_ID_KEYCHAIN_CIPHER (0xba)
#define JOYBUS_COMMAND_ID_KEYCHAIN_DECIPHER (0xab)

#define BIO_CORE (0)
#define JOYBUS_DATA_PIN (2)
#define MAX_PAYLOAD_LEN (36)

typedef uint32_t (*joybus_callback_t)(uint32_t ilen, uint8_t* in, uint8_t* out);

void joybus_init(joybus_callback_t callback);
