#ifndef TERMINAL_V21_COMMANDS_H
#define TERMINAL_V21_COMMANDS_H

#include <stdint.h>

struct terminal;
/* 处理已通过帧校验的下行命令。reply 由会话层清零并预填流水号与消息 ID。 */
/* 校验并应用一条 V2.1 下行控制指令。 */
const char *apply_v21_command(struct terminal *t, uint16_t id, const uint8_t *body,
			      uint16_t length, uint8_t reply[9]);

#endif
