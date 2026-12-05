#pragma once

#include <stdint.h>
#include <libdragon.h>

// Copied from libdragon

/**
 * @anchor JOYBUS_COMMAND_ID
 * @name Joybus command identifiers
 * @{
 */
/** @brief "Reset" Joybus command identifier. */
#define JOYBUS_COMMAND_ID_RESET                       0xFF
/** @brief "Identify" Joybus command identifier. */
#define JOYBUS_COMMAND_ID_IDENTIFY                    0x00
