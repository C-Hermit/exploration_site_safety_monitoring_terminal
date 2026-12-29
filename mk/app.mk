# 主程序、板上单项工具和 HAL 共用编译规则，产物按源码相对路径分层。
TERMINAL_DIRS := core config monitor ui modem platform platform/v21 platform/track
TERMINAL_SRC := app/terminal/main.c \
                $(foreach dir,$(TERMINAL_DIRS),$(wildcard app/terminal/$(dir)/*.c))
HAL_SRC := $(filter-out hal/relay.c,$(wildcard hal/*.c))
TOOL_SRC := $(wildcard tools/hardware/*_test.c)
TOOL_NAMES := $(basename $(notdir $(TOOL_SRC)))
TERMINAL_OBJS := $(addprefix $(OBJ)/,$(TERMINAL_SRC:.c=.o))
HAL_OBJS := $(addprefix $(OBJ)/,$(HAL_SRC:.c=.o))
TOOL_OBJS := $(addprefix $(OBJ)/,$(TOOL_SRC:.c=.o))
HAL_LIB := $(OBJ)/libhal.a

.PHONY: app apps terminal hal $(TOOL_NAMES)
app: terminal
apps: terminal $(TOOL_NAMES)
hal: $(HAL_LIB)
terminal $(TOOL_NAMES): %: $(BIN)/%

# 仅交叉编译的板端程序可加载内核模块或校时；原生主机测试不执行系统管理命令。
ifneq ($(strip $(CROSS_COMPILE)),)
$(OBJ)/app/terminal/core/drivers.o $(OBJ)/app/terminal/ui/clock.o: override CPPFLAGS += -DTERMINAL_BOARD
endif

$(TERMINAL_OBJS): override CPPFLAGS += -Iapp/terminal
$(TERMINAL_OBJS): override CFLAGS += -pthread
$(OBJ)/hal/adc.o $(OBJ)/hal/led.o: override CPPFLAGS += -DCONFIG_$(BOARD)

$(BIN)/terminal: $(TERMINAL_OBJS) $(HAL_LIB) | $(BIN)/path.txt
	@mkdir -p $(@D)
	$(CC) $(LDFLAGS) -o $@ $^ -pthread -lrt $(LDLIBS)

# 只在首次构建时复制路线，保留用户自行替换的文件。
$(BIN)/path.txt: | data/path.txt
	@mkdir -p $(@D)
	cp data/path.txt $@

$(BIN)/%: $(OBJ)/tools/hardware/%.o $(HAL_LIB)
	@mkdir -p $(@D)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(HAL_LIB): $(HAL_OBJS)
	@rm -f $@
	$(AR) rcs $@ $^

$(OBJ)/%.o: %.c Makefile config.mk mk/app.mk
	@mkdir -p $(@D)
	$(CC) -Iinclude $(CPPFLAGS) -std=gnu99 $(CFLAGS) -MMD -MP -MF $(@:.o=.d) -MT $@ -c $< -o $@

.SECONDARY: $(TOOL_OBJS)
-include $(HAL_OBJS:.o=.d) $(TOOL_OBJS:.o=.d) $(TERMINAL_OBJS:.o=.d)
