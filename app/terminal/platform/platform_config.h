#ifndef TERMINAL_PLATFORM_CONFIG_H
#define TERMINAL_PLATFORM_CONFIG_H

#include "config/settings.h"
#include <stdbool.h>
#include <stdint.h>

struct platform_config {
	bool enabled, v21;
	char ip[16];
	unsigned int version;
	uint16_t port;
	uint8_t identity[12];
};

struct terminal;
bool prepare_platform(const struct settings *settings, bool demo,
		      struct platform_config *platform);

#endif
